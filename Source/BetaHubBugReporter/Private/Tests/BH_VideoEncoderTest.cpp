// Copyright (c) 2024-2026 Upsoft sp. z o. o.
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BH_VideoEncoder.h"
#include "BH_FrameBuffer.h"
#include "BH_Frame.h"
#include "BH_FFmpeg.h"
#include "BH_Log.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformFileManager.h"
// IPlatformFile itself lives here. PlatformFileManager.h only declares FPlatformFileManager and does
// not pull this in on every engine version, so relying on it compiles by luck of unity grouping.
#include "GenericPlatform/GenericPlatformFile.h"

// windows.h can leak DeleteFile -> DeleteFileW here too (see BH_VideoEncoder.cpp); undo it so the
// physical-file cleanup calls below resolve to IPlatformFile::DeleteFile on every engine version.
#ifdef DeleteFile
#undef DeleteFile
#endif

// EAutomationTestFlags::ApplicationContextMask was refactored into a standalone
// EAutomationTestFlags_ApplicationContextMask constant in UE 5.4+. Spell the context flags out explicitly
// instead - the individual enumerators exist as EAutomationTestFlags::X in every UE 5.x version, so this
// compiles on 5.3-5.7 without a version guard.
#define BH_AUTOMATION_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext \
    | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

namespace
{
    // A solid-colour BGRA frame the encoder can stream to ffmpeg (Data is FColor == BGRA byte layout).
    TSharedPtr<FBH_Frame> MakeSolidFrame(int32 W, int32 H, FColor Color)
    {
        TSharedPtr<FBH_Frame> Frame = MakeShared<FBH_Frame>(W, H);
        for (FColor& Px : Frame->Data)
        {
            Px = Color;
        }
        return Frame;
    }

    FString SegmentsDirPath()
    {
        return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("BH_VideoSegments")));
    }
}

// Happy path: drive the real encoder with synthetic frames through the real ffmpeg binary, then merge,
// and assert a valid mp4 is produced. Exercises the physical-layer segment lifecycle end to end and
// proves StopRecording's join returns (no freeze) on a healthy recording.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHVideoEncoderHappyPathTest,
    "BetaHub.VideoEncoder.HappyPath",
    BH_AUTOMATION_TEST_FLAGS)

bool FBHVideoEncoderHappyPathTest::RunTest(const FString& Parameters)
{
    const FString FFmpegPath = BH_FFmpeg::GetFFmpegPath();
    if (FFmpegPath.IsEmpty() || !FPaths::FileExists(FFmpegPath))
    {
        AddError(FString::Printf(TEXT("Bundled ffmpeg not found at '%s' - cannot run encoder integration test."), *FFmpegPath));
        return false;
    }

    IPlatformFile& Phys = IPlatformFile::GetPlatformPhysical();
    const FString SegDir = SegmentsDirPath();

    // Clear a stale FILE named BH_VideoSegments left by the fail-fast test so dir creation can succeed.
    if (Phys.FileExists(*SegDir))
    {
        Phys.DeleteFile(*SegDir);
    }

    const int32 W = 320, H = 240, FPS = 30;

    TSharedPtr<FBH_FrameSource> FrameSource = MakeShared<FBH_FrameSource>();
    FrameSource->SetFrame(MakeSolidFrame(W, H, FColor(0, 128, 255, 255)));

    // 60s nominal duration so RemoveOldSegments keeps our short recording's single segment.
    TUniquePtr<BH_VideoEncoder> Encoder = MakeUnique<BH_VideoEncoder>(
        FPS, FTimespan(0, 1, 0), W, H, FrameSource, /*bH264PassThrough*/ false);

    Encoder->StartRecording();

    // Let the encoder thread stream ~3s of frames to ffmpeg.
    FPlatformProcess::Sleep(3.0f);

    Encoder->StopRecording(); // joins the encoder thread; must return (a freeze regression would hang here)

    const FString MergedPath = Encoder->MergeSegments(12);

    TestTrue(TEXT("MergeSegments returned a path"), !MergedPath.IsEmpty());
    if (!MergedPath.IsEmpty())
    {
        const bool bExists = Phys.FileExists(*MergedPath);
        TestTrue(TEXT("merged mp4 exists on the physical disk"), bExists);
        if (bExists)
        {
            const int64 Size = Phys.FileSize(*MergedPath);
            TestTrue(TEXT("merged mp4 is non-empty"), Size > 1024);
            AddInfo(FString::Printf(TEXT("Merged file: %s (%lld bytes)"), *MergedPath, Size));
            Phys.DeleteFile(*MergedPath);
        }
    }

    Encoder.Reset(); // destructor Stop + join must not hang
    return true;
}

// Fail fast: make the segments path unusable (a file where the directory should be) so the write-probe
// fails. StartRecording must refuse and the whole start/stop/destroy cycle must stay prompt - a freeze
// regression would blow past the time bound instead.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHVideoEncoderFailFastTest,
    "BetaHub.VideoEncoder.FailFastUnwritableDir",
    BH_AUTOMATION_TEST_FLAGS)

bool FBHVideoEncoderFailFastTest::RunTest(const FString& Parameters)
{
    // The product correctly logs errors when it refuses to record into an unwritable dir. The automation
    // framework fails any test that emits a LogError, so declare those messages as expected - they are the
    // proof the fail-fast path fired, not a test failure.
    //
    // The pattern is compiled to a regex, and UE 5.3 matches it CASE-SENSITIVELY (later versions do not),
    // so it must not span a letter whose case differs between messages. The product logs three variants:
    //   "BetaHub video segments directory is not writable: ..."
    //   "Cannot start recording. Video segments directory is not writable: ..."
    //   "Cannot run encoding. Video segments directory is not writable: ..."
    // Starting the pattern after that v/V is what makes one declaration cover all three on every version.
    AddExpectedError(TEXT("segments directory is not writable"), EAutomationExpectedErrorFlags::Contains, 0);

    IPlatformFile& Phys = IPlatformFile::GetPlatformPhysical();
    const FString SegDir = SegmentsDirPath();

    // Remove any real dir, then drop a FILE with that exact name so CreateDirectoryTree and the
    // write-probe both fail -> bOutputDirWritable == false.
    if (Phys.DirectoryExists(*SegDir))
    {
        Phys.DeleteDirectoryRecursively(*SegDir);
    }
    if (!Phys.FileExists(*SegDir))
    {
        if (IFileHandle* Blocker = Phys.OpenWrite(*SegDir))
        {
            delete Blocker;
        }
    }
    TestTrue(TEXT("placed a file where the segments dir should be"), Phys.FileExists(*SegDir));

    const int32 W = 320, H = 240, FPS = 30;
    TSharedPtr<FBH_FrameSource> FrameSource = MakeShared<FBH_FrameSource>();
    FrameSource->SetFrame(MakeSolidFrame(W, H, FColor::Red));

    const double Start = FPlatformTime::Seconds();
    {
        TUniquePtr<BH_VideoEncoder> Encoder = MakeUnique<BH_VideoEncoder>(
            FPS, FTimespan(0, 1, 0), W, H, FrameSource, false);

        Encoder->StartRecording(); // must refuse: unwritable dir, no ffmpeg launched, no hang
        FPlatformProcess::Sleep(0.5f);
        Encoder->StopRecording();

        const FString MergedPath = Encoder->MergeSegments(12);
        TestTrue(TEXT("no video produced when the dir is unwritable"), MergedPath.IsEmpty());
    } // encoder destructor join happens here

    const double Elapsed = FPlatformTime::Seconds() - Start;
    TestTrue(TEXT("start/stop/destroy stayed prompt (no freeze)"), Elapsed < 10.0);
    AddInfo(FString::Printf(TEXT("Fail-fast cycle took %.2fs"), Elapsed));

    if (Phys.FileExists(*SegDir))
    {
        Phys.DeleteFile(*SegDir);
    }
    return true;
}

// Unique merged names: two encoders (standing in for two reports submitted close together) must produce
// two DISTINCT merged files that coexist on disk. Background upload keeps the first report's merged file
// alive while it uploads, so a second report merging in the meantime must not reuse the same path and
// clobber it. Guards the GUID-suffixed name added for background upload (see BH_VideoEncoder::MergeSegments).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHVideoEncoderUniqueMergedNamesTest,
    "BetaHub.VideoEncoder.UniqueMergedNames",
    BH_AUTOMATION_TEST_FLAGS)

bool FBHVideoEncoderUniqueMergedNamesTest::RunTest(const FString& Parameters)
{
    const FString FFmpegPath = BH_FFmpeg::GetFFmpegPath();
    if (FFmpegPath.IsEmpty() || !FPaths::FileExists(FFmpegPath))
    {
        AddError(FString::Printf(TEXT("Bundled ffmpeg not found at '%s' - cannot run encoder integration test."), *FFmpegPath));
        return false;
    }

    IPlatformFile& Phys = IPlatformFile::GetPlatformPhysical();
    const FString SegDir = SegmentsDirPath();
    if (Phys.FileExists(*SegDir))
    {
        Phys.DeleteFile(*SegDir);
    }

    const int32 W = 320, H = 240, FPS = 30;

    // Record + merge with a fresh encoder, returning the merged path (left on disk for the caller to check).
    auto RecordAndMerge = [&](FColor Color) -> FString
    {
        TSharedPtr<FBH_FrameSource> FrameSource = MakeShared<FBH_FrameSource>();
        FrameSource->SetFrame(MakeSolidFrame(W, H, Color));

        TUniquePtr<BH_VideoEncoder> Encoder = MakeUnique<BH_VideoEncoder>(
            FPS, FTimespan(0, 1, 0), W, H, FrameSource, /*bH264PassThrough*/ false);
        Encoder->StartRecording();
        FPlatformProcess::Sleep(3.0f);
        Encoder->StopRecording();
        return Encoder->MergeSegments(12);
    };

    // First report's merged file - deliberately kept on disk while the second report merges.
    const FString PathA = RecordAndMerge(FColor(0, 128, 255, 255));
    TestTrue(TEXT("first merge returned a path"), !PathA.IsEmpty());
    TestTrue(TEXT("first merged file exists"), !PathA.IsEmpty() && Phys.FileExists(*PathA));

    const FString PathB = RecordAndMerge(FColor(255, 128, 0, 255));
    TestTrue(TEXT("second merge returned a path"), !PathB.IsEmpty());
    TestTrue(TEXT("second merged file exists"), !PathB.IsEmpty() && Phys.FileExists(*PathB));

    TestTrue(TEXT("the two reports produced distinct merged paths"), PathA != PathB);
    // The core guarantee: the first file was not clobbered by the second merge.
    TestTrue(TEXT("both merged files coexist on disk"),
        !PathA.IsEmpty() && !PathB.IsEmpty() && Phys.FileExists(*PathA) && Phys.FileExists(*PathB));

    // Tighten the guard to the GUID suffix, not the 1-second timestamp (the two merges above are ~3s apart,
    // so their timestamps already differ - distinct paths alone would still pass on a timestamp-only name).
    // The merged basename must be Gameplay_<date>_<time>_<guid>: 4 underscore-separated parts, with the GUID
    // differing between reports. A revert to the old timestamp-only name (3 parts) fails here - that is the
    // exact regression this test protects, since two reports in the same wall-clock second would otherwise
    // collide and one would clobber the other mid-upload.
    TArray<FString> PartsA, PartsB;
    FPaths::GetBaseFilename(PathA).ParseIntoArray(PartsA, TEXT("_"));
    FPaths::GetBaseFilename(PathB).ParseIntoArray(PartsB, TEXT("_"));
    TestEqual(TEXT("merged name A is Gameplay_<date>_<time>_<guid> (4 parts)"), PartsA.Num(), 4);
    TestEqual(TEXT("merged name B is Gameplay_<date>_<time>_<guid> (4 parts)"), PartsB.Num(), 4);
    if (PartsA.Num() == 4 && PartsB.Num() == 4)
    {
        TestNotEqual(TEXT("the GUID suffix differs between the two reports"), PartsA[3], PartsB[3]);
    }

    if (!PathA.IsEmpty() && Phys.FileExists(*PathA)) { Phys.DeleteFile(*PathA); }
    if (!PathB.IsEmpty() && Phys.FileExists(*PathB)) { Phys.DeleteFile(*PathB); }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHVideoEncoderMergeArgumentsTest,
    "BetaHub.VideoEncoder.MergeArgumentsNeverAsk",
    BH_AUTOMATION_TEST_FLAGS)

bool FBHVideoEncoderMergeArgumentsTest::RunTest(const FString& Parameters)
{
    // The merge runs while the game waits for it. ffmpeg must never stop to ask on stdin (for example
    // "Overwrite? [y/N]" over an existing file): nothing answers, and the game would freeze.
    const FString Args = BH_VideoEncoder::MergeArguments(TEXT("C:/Saved/concat.txt"), TEXT("C:/Saved/Gameplay.mp4"));
    TestEqual(TEXT("merge arguments"), Args,
              FString(TEXT("-nostdin -y -f concat -safe 0 -i \"C:/Saved/concat.txt\" -c copy \"C:/Saved/Gameplay.mp4\"")));
    return true;
}

// Named, not anonymous: unity builds merge this file with the other tests.
namespace BH_VideoEncoderRestartTest
{
    /** The segments in the folder, in name order: the order MergeSegments joins them in. */
    TArray<FString> Segments()
    {
        TArray<FString> Names;
        IPlatformFile::GetPlatformPhysical().IterateDirectory(*SegmentsDirPath(), [&Names](const TCHAR* Path, bool bIsDirectory)
        {
            if (!bIsDirectory && FString(Path).EndsWith(TEXT(".mp4")))
            {
                Names.Add(FPaths::GetCleanFilename(Path));
            }
            return true;
        });
        Names.Sort();
        return Names;
    }
}

// The report form stops the recorder and, closed without the video, starts it again. The new segments
// must come after the ones from before the form, or the trim deletes the new ones and the next video
// takes the old ones.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHVideoEncoderRestartTest,
    "BetaHub.VideoEncoder.RestartKeepsNewestLast",
    BH_AUTOMATION_TEST_FLAGS)

bool FBHVideoEncoderRestartTest::RunTest(const FString& Parameters)
{
    using namespace BH_VideoEncoderRestartTest;
    const FString FFmpegPath = BH_FFmpeg::GetFFmpegPath();
    if (FFmpegPath.IsEmpty() || !FPaths::FileExists(FFmpegPath))
    {
        AddError(FString::Printf(TEXT("Bundled ffmpeg not found at '%s' - cannot run encoder integration test."), *FFmpegPath));
        return false;
    }
    IPlatformFile& Phys = IPlatformFile::GetPlatformPhysical();
    if (Phys.FileExists(*SegmentsDirPath()))
    {
        Phys.DeleteFile(*SegmentsDirPath());
    }

    const int32 W = 320, H = 240, FPS = 30;
    TSharedPtr<FBH_FrameSource> FrameSource = MakeShared<FBH_FrameSource>();
    FrameSource->SetFrame(MakeSolidFrame(W, H, FColor::Red));
    TUniquePtr<BH_VideoEncoder> Encoder = MakeUnique<BH_VideoEncoder>(
        FPS, FTimespan(0, 0, 20), W, H, FrameSource, /*bH264PassThrough*/ false);
    const TSet<FString> Unrelated(Segments());

    // Two segments before the form opens. ffmpeg cuts at the first keyframe after 10 s, which can
    // come several seconds later; 20 s gives two.
    Encoder->StartRecording();
    FPlatformProcess::Sleep(20.0f);
    Encoder->StopRecording();
    TArray<FString> Before = Segments().FilterByPredicate([&Unrelated](const FString& Name) { return !Unrelated.Contains(Name); });

    // The form closes without the video: the recorder starts again.
    FrameSource->SetFrame(MakeSolidFrame(W, H, FColor::Blue));
    Encoder->StartRecording();
    FPlatformProcess::Sleep(3.0f);
    Encoder->StopRecording();
    TArray<FString> After = Segments().FilterByPredicate([&Unrelated](const FString& Name) { return !Unrelated.Contains(Name); });

    AddInfo(FString::Printf(TEXT("before the restart: %s; after: %s"), *FString::Join(Before, TEXT(" ")), *FString::Join(After, TEXT(" "))));
    TestTrue(TEXT("segments before the restart"), Before.Num() > 0);
    const FString* New = After.FindByPredicate([&Before](const FString& Name) { return !Before.Contains(Name); });
    TestNotNull(TEXT("the restart wrote a segment of its own, not over an old one"), New);
    if (New)
    {
        TestTrue(TEXT("and it comes after every old one"), Before.ContainsByPredicate([New](const FString& Old) { return Old < *New; })
                 && !Before.ContainsByPredicate([New](const FString& Old) { return Old > *New; }));
    }

    Encoder.Reset();
    for (const FString& Name : After)
    {
        Phys.DeleteFile(*(SegmentsDirPath() / Name));
    }
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
