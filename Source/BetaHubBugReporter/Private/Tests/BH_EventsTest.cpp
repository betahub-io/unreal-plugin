// Copyright (c) 2024-2026 Upsoft sp. z o. o.
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BH_EventLog.h"
#include "BH_EventsModule.h"
#include "BH_ExtensionTestUtil.h"
#include "BH_GameInstanceSubsystem.h"
#include "BH_PluginSettings.h"
#include "BH_ReportModules.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/StrongObjectPtr.h"

#define BH_EVENTS_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext \
    | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
// A game instance's subsystem has no modules on a dedicated server: as the Extension suite.
#define BH_EVENTS_GAME_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext \
    | EAutomationTestFlags::ProductFilter)

// Named, not anonymous: unity builds merge this file with the other tests.
namespace BH_EventsTest
{
    FBH_GameEvent Event(const TCHAR* Name, double Time, TArray<TPair<FString, FString>> Values = {})
    {
        FBH_GameEvent E;
        E.Name = Name;
        E.Time = Time;
        E.Values = MoveTemp(Values);
        return E;
    }

    TArray<FString> Names(const TArray<FBH_GameEvent>& Events)
    {
        TArray<FString> Out;
        for (const FBH_GameEvent& E : Events)
        {
            Out.Add(E.Name);
        }
        return Out;
    }

    TSharedPtr<FJsonObject> ParseEventsJson(const FString& Text)
    {
        TSharedPtr<FJsonObject> Root;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root);
        return Root;
    }

    /** The events settings as a test sets them, put back when it ends. */
    struct FSettings
    {
        UBH_PluginSettings* Settings = GetMutableDefault<UBH_PluginSettings>();
        bool bEnable, bEngine;
        int32 MaxEvents;
        float MaxSeconds;
        float HitchMs;

        FSettings()
            : bEnable(Settings->bEnableEventsModule), bEngine(Settings->bRecordEngineEvents), MaxEvents(Settings->EventsMaxCount),
              MaxSeconds(Settings->EventsMaxSeconds), HitchMs(Settings->HitchThresholdMs)
        {
        }

        ~FSettings()
        {
            Settings->bEnableEventsModule = bEnable;
            Settings->bRecordEngineEvents = bEngine;
            Settings->EventsMaxCount = MaxEvents;
            Settings->EventsMaxSeconds = MaxSeconds;
            Settings->HitchThresholdMs = HitchMs;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHEventsLogTest, "BetaHub.Modules.Events.Log", BH_EVENTS_TEST_FLAGS)
bool FBHEventsLogTest::RunTest(const FString& Parameters)
{
    using namespace BH_EventsTest;
    {
        FBH_EventLimits Limits;
        Limits.MaxEvents = 3;
        FBH_EventLog Log(Limits);
        for (int32 i = 1; i <= 5; ++i)
        {
            Log.Add(Event(*FString::Printf(TEXT("e%d"), i), i));
        }
        TestEqual(TEXT("the newest within the count"), Names(Log.Window(5.0)), TArray<FString>{TEXT("e3"), TEXT("e4"), TEXT("e5")});
    }
    {
        FBH_EventLimits Limits;
        Limits.MaxAgeSeconds = 10.0;
        FBH_EventLog Log(Limits);
        Log.Add(Event(TEXT("old"), 0.0));
        Log.Add(Event(TEXT("middle"), 5.0));
        Log.Add(Event(TEXT("new"), 20.0));
        TestEqual(TEXT("older than the limit go as new ones come"), Log.Num(), 1);
        TestEqual(TEXT("the window at the form opening"), Names(Log.Window(25.0)), TArray<FString>{TEXT("new")});
        TestEqual(TEXT("and none once all are too old"), Log.Window(31.0).Num(), 0);
    }
    {
        FBH_EventLimits Limits;
        Limits.MaxBytes = 3 * FBH_EventLog::Bytes(Event(TEXT("same"), 0.0));
        FBH_EventLog Log(Limits);
        for (int32 i = 0; i < 6; ++i)
        {
            Log.Add(Event(TEXT("same"), i));
        }
        TestEqual(TEXT("within the bytes"), Log.Num(), 3);
    }
    {
        // The limit holds for the file, where a control character is written as six bytes.
        FBH_EventLimits Limits;
        Limits.MaxBytes = 4096;
        FBH_EventLog Log(Limits);
        const FString Controls = FString::ChrN(FBH_EventLog::MaxValueChars, TEXT('\x01'));
        for (int32 i = 0; i < 50; ++i)
        {
            Log.Add(Event(TEXT("note"), i, {{TEXT("text"), Controls}}));
        }
        const int32 EmptyFileBytes = FTCHARToUTF8(*BH_EventsReport::Json({}, 50.0)).Length();
        const int32 FileBytes = FTCHARToUTF8(*BH_EventsReport::Json(Log.Window(50.0), 50.0)).Length();
        TestTrue(FString::Printf(TEXT("the file's events within the bytes (%d of %d)"), FileBytes - EmptyFileBytes, Limits.MaxBytes),
                 FileBytes - EmptyFileBytes <= Limits.MaxBytes);
    }
    {
        FBH_EventLog Log(FBH_EventLimits{});
        Log.Add(Event(TEXT("log.error"), 1.0, {{TEXT("category"), TEXT("LogNet")}}), 1.0);
        Log.Add(Event(TEXT("log.error"), 1.5, {{TEXT("category"), TEXT("LogNet")}}), 1.0);
        Log.Add(Event(TEXT("log.error"), 1.6, {{TEXT("category"), TEXT("LogAI")}}), 1.0);
        Log.Add(Event(TEXT("log.error"), 3.0, {{TEXT("category"), TEXT("LogAI")}}), 1.0);
        const TArray<FBH_GameEvent> Window = Log.Window(3.0);
        if (TestEqual(TEXT("repeats within a second fold, others do not"), Window.Num(), 3))
        {
            TestEqual(TEXT("counted"), Window[0].Count, 2);
            TestEqual(TEXT("at the latest"), Window[0].Time, 1.5);
            TestEqual(TEXT("another category"), Window[1].Count, 1);
            TestEqual(TEXT("too late to fold"), Window[2].Count, 1);
        }
    }

    {
        // A repeat folds into its match even with another event in between; the kept one moves to the end, in time order.
        FBH_EventLog Log(FBH_EventLimits{});
        Log.Add(Event(TEXT("log.error"), 1.0, {{TEXT("category"), TEXT("LogNet")}}), 1.0);
        Log.Add(Event(TEXT("frame.hitch"), 1.2));
        Log.Add(Event(TEXT("log.error"), 1.5, {{TEXT("category"), TEXT("LogNet")}}), 1.0);
        const TArray<FBH_GameEvent> Window = Log.Window(2.0);
        TestEqual(TEXT("folded past the event between"), Names(Window), TArray<FString>{TEXT("frame.hitch"), TEXT("log.error")});
        TestTrue(TEXT("counted"), Window.Num() == 2 && Window[1].Count == 2);
    }
    {
        // An event that arrives late (a log error taken in a frame later) still takes its place in time.
        FBH_EventLog Log(FBH_EventLimits{});
        Log.Add(Event(TEXT("level.loaded"), 5.0));
        Log.Add(Event(TEXT("log.error"), 3.0));
        TestEqual(TEXT("in time order"), Names(Log.Window(6.0)), TArray<FString>{TEXT("log.error"), TEXT("level.loaded")});
    }

    TestTrue(TEXT("a name"), FBH_EventLog::CheckName(TEXT("player.died")).IsEmpty());
    TestTrue(TEXT("digits, dashes, underscores"), FBH_EventLog::CheckName(TEXT("quest_2-done")).IsEmpty());
    TestFalse(TEXT("empty"), FBH_EventLog::CheckName(TEXT("")).IsEmpty());
    TestFalse(TEXT("a space"), FBH_EventLog::CheckName(TEXT("player died")).IsEmpty());
    TestFalse(TEXT("not ASCII"), FBH_EventLog::CheckName(TEXT("gracz.zginął")).IsEmpty());
    TestFalse(TEXT("too long"), FBH_EventLog::CheckName(FString::ChrN(FBH_EventLog::MaxNameChars + 1, TEXT('a'))).IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHEventsReportTest, "BetaHub.Modules.Events.Report", BH_EVENTS_TEST_FLAGS)
bool FBHEventsReportTest::RunTest(const FString& Parameters)
{
    using namespace BH_EventsTest;
    FBH_GameEvent Loaded = Event(TEXT("level.loaded"), 88.0, {{TEXT("map"), TEXT("Bridge")}, {TEXT("seconds"), TEXT("3.2")}});
    Loaded.Source = EBH_EventSource::Engine;
    FBH_GameEvent Died = Event(TEXT("player.died"), 97.5, {{TEXT("cause"), TEXT("fall")}});
    Died.Location = FVector(100.0, -20.0, 5.5);
    FBH_GameEvent Errors = Event(TEXT("log.error"), 99.0, {{TEXT("category"), TEXT("LogNet")}});
    Errors.Source = EBH_EventSource::Engine;
    Errors.Count = 3;

    TestEqual(TEXT("the name BetaHub knows the file by"), BH_EventsReport::UploadName(), FString(TEXT("betahub-events-v1.json")));
    const TSharedPtr<FJsonObject> Root = ParseEventsJson(BH_EventsReport::Json({Loaded, Died, Errors}, 100.0));
    if (!TestTrue(TEXT("JSON"), Root.IsValid()))
    {
        return false;
    }
    TestEqual(TEXT("format"), Root->GetStringField(TEXT("format")), FString(TEXT("betahub-events")));
    TestEqual(TEXT("version"), static_cast<int32>(Root->GetNumberField(TEXT("version"))), 1);
    TestEqual(TEXT("ends when the form opened"), Root->GetStringField(TEXT("ends_at")), FString(TEXT("form_opened")));
    const TArray<TSharedPtr<FJsonValue>> Events = Root->GetArrayField(TEXT("events"));
    if (!TestEqual(TEXT("every event"), Events.Num(), 3))
    {
        return false;
    }
    const TSharedPtr<FJsonObject> First = Events[0]->AsObject();
    TestEqual(TEXT("seconds before the form opened"), First->GetNumberField(TEXT("seconds")), -12.0);
    TestEqual(TEXT("name"), First->GetStringField(TEXT("name")), FString(TEXT("level.loaded")));
    TestEqual(TEXT("recorded by the plugin"), First->GetStringField(TEXT("source")), FString(TEXT("engine")));
    TestEqual(TEXT("values by key"), First->GetObjectField(TEXT("values"))->GetStringField(TEXT("map")), FString(TEXT("Bridge")));
    TestFalse(TEXT("no location unless given"), First->HasField(TEXT("location")));
    TestFalse(TEXT("no count for one"), First->HasField(TEXT("count")));
    const TSharedPtr<FJsonObject> Second = Events[1]->AsObject();
    TestEqual(TEXT("recorded by the game"), Second->GetStringField(TEXT("source")), FString(TEXT("game")));
    const TArray<TSharedPtr<FJsonValue>> Where = Second->GetArrayField(TEXT("location"));
    TestTrue(TEXT("x, y, z"), Where.Num() == 3 && Where[0]->AsNumber() == 100.0 && Where[2]->AsNumber() == 5.5);
    TestEqual(TEXT("folded repeats counted"), static_cast<int32>(Events[2]->AsObject()->GetNumberField(TEXT("count"))), 3);

    // Numbers as BetaHub reads them: not 17 digits of binary noise.
    FBH_GameEvent Late = Event(TEXT("chest.opened"), 96.9, {{TEXT("note"), TEXT("a \"quoted\" path\\x")}});
    Late.Location = FVector(1200.5, -340.0, 88.25);
    const FString Raw = BH_EventsReport::Json({Late}, 100.0);
    TestTrue(TEXT("seconds to the hundredth"), Raw.Contains(TEXT("\"seconds\":-3.1,")));
    TestTrue(TEXT("location to the hundredth"), Raw.Contains(TEXT("[1200.5,-340.0,88.25]")));
    const TSharedPtr<FJsonObject> Escaped = ParseEventsJson(Raw);
    TestTrue(TEXT("quotes and backslashes survive"), Escaped.IsValid()
        && Escaped->GetArrayField(TEXT("events"))[0]->AsObject()->GetObjectField(TEXT("values"))->GetStringField(TEXT("note")) == TEXT("a \"quoted\" path\\x"));

    const FString Preview = BH_EventsReport::Preview({Loaded, Died, Errors}, 100.0);
    TestTrue(TEXT("one line per event, with its values"), Preview.Contains(TEXT("-12.0 s  level.loaded  map=Bridge seconds=3.2")));
    TestTrue(TEXT("a repeat count"), Preview.Contains(TEXT("log.error  category=LogNet (3\u00D7)")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHEventsModuleTest, "BetaHub.Modules.Events.Module", BH_EVENTS_TEST_FLAGS)
bool FBHEventsModuleTest::RunTest(const FString& Parameters)
{
    using namespace BH_EventsTest;
    FSettings Saved;
    Saved.Settings->bRecordEngineEvents = true;
    Saved.Settings->HitchThresholdMs = 250.0f;
    TStrongObjectPtr<UBH_EventsModule> Module(NewObject<UBH_EventsModule>());
    Module->Start();

    TestTrue(TEXT("a game's event"), Module->RecordGameEvent(TEXT("player.died"), {{TEXT("cause"), TEXT("fall")}}, FVector(1.0, 2.0, 3.0)));
    // Twice in this test: here, and with the module off below. The framework takes one expectation per message.
    AddExpectedError(TEXT("cannot name an event"), EAutomationExpectedErrorFlags::Contains, 2);
    TestFalse(TEXT("a bad name is refused"), Module->RecordGameEvent(TEXT("player died"), {}, {}));
    TMap<FString, FString> TooMany;
    for (int32 i = 0; i <= FBH_EventLog::MaxValues; ++i)
    {
        TooMany.Add(FString::Printf(TEXT("k%d"), i), TEXT("v"));
    }
    AddExpectedError(TEXT("values at most"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("too many values are refused"), Module->RecordGameEvent(TEXT("quest.done"), TooMany, {}));
    AddExpectedError(TEXT("characters at most"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("a long value is refused"),
              Module->RecordGameEvent(TEXT("quest.done"), {{TEXT("note"), FString::ChrN(FBH_EventLog::MaxValueChars + 1, TEXT('x'))}}, {}));
    AddExpectedError(TEXT("is not a place"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("a location that is not a number is refused, or the file breaks"),
              Module->RecordGameEvent(TEXT("chest.opened"), {}, FVector(NAN, 0.0, 0.0)));

    // A frame over the threshold is a hitch; a normal one is not. Hitches within a second are one, with the longest.
    const double Now = FPlatformTime::Seconds();
    Module->AddFrame(0.016, Now - 0.7);
    Module->AddFrame(0.8, Now - 0.6);
    Module->AddFrame(0.3, Now - 0.1);

    Module->OnFormOpened();
    TArray<FBH_ReportAttachment> Rows;
    Module->AddAttachments(Rows);
    if (!TestEqual(TEXT("one row"), Rows.Num(), 1))
    {
        Module->Stop();
        return false;
    }
    TestEqual(TEXT("row name"), Rows[0].Name.ToString(), FString(TEXT("Events")));
    const FString Preview = Module->PreviewText(UBH_EventsModule::RowId);
    TestTrue(TEXT("the game's event"), Preview.Contains(TEXT("player.died  cause=fall")));
    TestTrue(TEXT("the hitches, folded, with the longest"), Preview.Contains(TEXT("frame.hitch  ms=800 (2\u00D7)")));
    TestFalse(TEXT("no hitch for a normal frame"), Preview.Contains(TEXT("ms=16")));

    FBH_ModuleContribution Collected;
    Module->Collect({UBH_EventsModule::RowId}, [&Collected](FBH_ModuleContribution C) { Collected = MoveTemp(C); });
    if (TestEqual(TEXT("the file fills the row"), Collected.Attachments.Num(), 1))
    {
        const FBH_ReportAttachment& File = Collected.Attachments[0];
        TestEqual(TEXT("same row"), File.Id, UBH_EventsModule::RowId);
        TestEqual(TEXT("the name BetaHub knows it by"), File.UploadName, FString(TEXT("betahub-events-v1.json")));
        TestTrue(TEXT("deleted after the upload"), File.bRemoveAfterUpload);
        FString Text;
        FFileHelper::LoadFileToString(Text, *File.FilePath);
        const TSharedPtr<FJsonObject> Root = ParseEventsJson(Text);
        TestTrue(TEXT("the events in the file"), Text.Contains(TEXT("player.died")) && Text.Contains(TEXT("frame.hitch")));
        IFileManager::Get().Delete(*File.FilePath);
    }
    FBH_ModuleContribution LeftOut;
    Module->Collect({}, [&LeftOut](FBH_ModuleContribution C) { LeftOut = MoveTemp(C); });
    TestEqual(TEXT("row left out: no file"), LeftOut.Attachments.Num(), 0);
    Module->Stop();

    // A bad event is refused even while the module is off, so a developer sees it before switching the module on.
    TStrongObjectPtr<UBH_EventsModule> Off(NewObject<UBH_EventsModule>());
    TestFalse(TEXT("refused while off"), Off->RecordGameEvent(TEXT("bad name"), {}, {}));
    TestFalse(TEXT("and a good one is not recorded while off"), Off->RecordGameEvent(TEXT("good.name"), {}, {}));

    // Without the engine's events, the game's own still go.
    Saved.Settings->bRecordEngineEvents = false;
    TStrongObjectPtr<UBH_EventsModule> GameOnly(NewObject<UBH_EventsModule>());
    GameOnly->Start();
    GameOnly->RecordGameEvent(TEXT("checkpoint.reached"), {}, {});
    GameOnly->AddFrame(0.8, FPlatformTime::Seconds());
    GameOnly->OnFormOpened();
    const FString GamePreview = GameOnly->PreviewText(UBH_EventsModule::RowId);
    TestTrue(TEXT("the game's event"), GamePreview.Contains(TEXT("checkpoint.reached")));
    TestFalse(TEXT("no hitch"), GamePreview.Contains(TEXT("frame.hitch")));
    GameOnly->Stop();
    return true;
}

/** The errors this test writes to the log are its input, not its failures. */
class FBHEventsLogErrorsTestBase : public FAutomationTestBase
{
public:
    FBHEventsLogErrorsTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
    virtual bool SuppressLogErrors() override { return true; }
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FBHEventsLogErrorsTest, FBHEventsLogErrorsTestBase, "BetaHub.Modules.Events.LogErrors", BH_EVENTS_TEST_FLAGS)
bool FBHEventsLogErrorsTest::RunTest(const FString& Parameters)
{
    using namespace BH_EventsTest;
    FSettings Saved;
    Saved.Settings->bRecordEngineEvents = true;
    TStrongObjectPtr<UBH_EventsModule> Module(NewObject<UBH_EventsModule>());
    Module->Start();
    // Straight into the log, as a game's UE_LOG gets there; in a test the framework takes UE_LOG errors for itself.
    GLog->Serialize(TEXT("the sword fell through the floor"), ELogVerbosity::Error, FName(TEXT("LogTemp")));
    GLog->Serialize(TEXT("the sword fell through the floor"), ELogVerbosity::Error, FName(TEXT("LogTemp")));
    GLog->Serialize(TEXT("only a warning"), ELogVerbosity::Warning, FName(TEXT("LogTemp")));
    // A game event comes after the errors, while they may still be on their way through the log.
    FPlatformProcess::Sleep(0.01f);
    Module->RecordGameEvent(TEXT("after.errors"), {}, {});
    GLog->FlushThreadedLogs();
    // Opening the form takes in what the log has handed over by then, with no frame in between.
    Module->OnFormOpened();
    const FString Preview = Module->PreviewText(UBH_EventsModule::RowId);
    TArray<FString> Lines;
    Preview.ParseIntoArrayLines(Lines);
    TestTrue(TEXT("in time order: the errors, then the game's event"), Lines.Num() == 2 && Lines[0].Contains(TEXT("log.error")) && Lines[1].Contains(TEXT("after.errors")));
    TestTrue(TEXT("the errors, folded, with their category"), Preview.Contains(TEXT("log.error  category=LogTemp (2\u00D7)")));
    TestFalse(TEXT("never their text"), Preview.Contains(TEXT("sword")));
    TestFalse(TEXT("not a warning"), Preview.Contains(TEXT("warning")));
    Module->Stop();

    Saved.Settings->bRecordEngineEvents = false;
    TStrongObjectPtr<UBH_EventsModule> GameOnly(NewObject<UBH_EventsModule>());
    GameOnly->Start();
    GLog->Serialize(TEXT("not recorded as an event"), ELogVerbosity::Error, FName(TEXT("LogTemp")));
    GLog->FlushThreadedLogs();
    GameOnly->Drain();
    GameOnly->OnFormOpened();
    TestTrue(TEXT("without the engine's events, no log errors"), GameOnly->PreviewText(UBH_EventsModule::RowId).IsEmpty());
    GameOnly->Stop();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHEventsFromGameTest, "BetaHub.Extension.RecordEvent", BH_EVENTS_GAME_TEST_FLAGS)
bool FBHEventsFromGameTest::RunTest(const FString& Parameters)
{
    using namespace BH_EventsTest;
    FSettings Saved;
    BH_ExtensionTest::FGame Game;
    UBH_GameInstanceSubsystem* Subsystem = Game.Subsystem();
    UBH_EventsModule* Events = Subsystem ? Cast<UBH_EventsModule>(Subsystem->GetModules()->Find(UBH_EventsModule::Id)) : nullptr;
    if (!TestNotNull(TEXT("the events module is the plugin's own"), Events))
    {
        return false;
    }
    TestFalse(TEXT("off by default"), Subsystem->IsModuleEnabled(UBH_EventsModule::Id));
    TestFalse(TEXT("an event while the module is off goes nowhere"), Subsystem->RecordEvent(TEXT("player.died"), {}));

    Subsystem->SetModuleEnabled(UBH_EventsModule::Id, true);
    Subsystem->GetModules()->Start(TEXT(""));
    TestTrue(TEXT("recorded once it runs"), Subsystem->RecordEvent(TEXT("player.died"), {{TEXT("cause"), TEXT("fall")}}));
    TestTrue(TEXT("with a place in the world"), Subsystem->RecordEventAt(TEXT("chest.opened"), FVector(10.0, 20.0, 30.0), {}));
    Events->OnFormOpened();
    const FString Preview = Events->PreviewText(UBH_EventsModule::RowId);
    TestTrue(TEXT("both events"), Preview.Contains(TEXT("player.died")) && Preview.Contains(TEXT("chest.opened")));
    Subsystem->GetModules()->Stop();
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
