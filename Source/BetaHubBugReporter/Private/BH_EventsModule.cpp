// Copyright (c) 2024-2026 Upsoft sp. z o. o.
#include "BH_EventsModule.h"
#include "BH_Log.h"
#include "BH_PluginSettings.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "UnrealClient.h"

#define LOCTEXT_NAMESPACE "BetaHubEvents"

const FName UBH_EventsModule::Id(TEXT("events"));
const FString UBH_EventsModule::RowId(TEXT("events-log"));

namespace
{
    /** Repeats of one error, hitches, or a window dragged to size, within this many seconds are one event. */
    constexpr double FoldSeconds = 1.0;
    /** The most log errors held between two drains; more are dropped until the next drain. */
    constexpr int32 MaxPendingLogErrors = 1000;
    constexpr double MillisecondsPerSecond = 1000.0;

    const UBH_PluginSettings& EventsSettings()
    {
        return *GetDefault<UBH_PluginSettings>();
    }

    /** "/Game/Maps/UEDPIE_0_Bridge" or "Bridge" -> "Bridge". */
    FString MapName(const FString& Path)
    {
        return FPackageName::GetShortName(UWorld::RemovePIEPrefix(Path));
    }

    bool IsPluginLogCategory(const FName& Category)
    {
#if NO_LOGGING
        // UE_LOG is compiled out (Shipping): the plugin writes nothing to the log, and its category has no name.
        return false;
#else
        return Category == LogBetaHub.GetCategoryName();
#endif
    }
}

/** Errors written to the game's log, from any thread: when and in which category; never the text. */
class FBH_LogErrorTap : public FOutputDevice
{
public:
    virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
    {
        const ELogVerbosity::Type Level = static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask);
        // The plugin's own errors (an event it refused) are the game developer's to read, not the report's.
        if ((Level != ELogVerbosity::Error && Level != ELogVerbosity::Fatal) || IsPluginLogCategory(Category))
        {
            return;
        }
        FScopeLock Lock(&Guard);
        if (Pending.Num() < MaxPendingLogErrors)
        {
            Pending.Add({Category, FPlatformTime::Seconds()});
        }
    }

    virtual bool CanBeUsedOnAnyThread() const override { return true; }
    virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

    TArray<TPair<FName, double>> Take()
    {
        FScopeLock Lock(&Guard);
        return MoveTemp(Pending);
    }

private:
    FCriticalSection Guard;
    TArray<TPair<FName, double>> Pending;
};

void UBH_EventsModule::BeginDestroy()
{
    Stop();
    Super::BeginDestroy();
}

bool UBH_EventsModule::IsEnabledByDefault() const
{
    return EventsSettings().bEnableEventsModule;
}

void UBH_EventsModule::Start()
{
    // Never twice over: the log device and the engine's delegates are bound once.
    Stop();
    const UBH_PluginSettings& Settings = EventsSettings();
    if (Settings.EventsMaxCount <= 0 || Settings.EventsMaxSeconds <= 0.0f)
    {
        UE_LOG(LogBetaHub, Error, TEXT("Events Max Count (%d) and Events Max Seconds (%.0f) must be above 0; the events module records nothing."),
            Settings.EventsMaxCount, Settings.EventsMaxSeconds);
        return;
    }
    FBH_EventLimits Limits;
    Limits.MaxEvents = Settings.EventsMaxCount;
    Limits.MaxAgeSeconds = Settings.EventsMaxSeconds;
    Log.Emplace(Limits);
    Frozen.Reset();
    if (Settings.bRecordEngineEvents)
    {
        HitchMs = Settings.HitchThresholdMs;
        BindEngine();
    }
    else
    {
        HitchMs = 0.0;
    }
    TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UBH_EventsModule::Tick));
}

void UBH_EventsModule::Stop()
{
    if (TickerHandle.IsValid())
    {
        FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
        TickerHandle.Reset();
    }
    UnbindEngine();
    Log.Reset();
    Frozen.Reset();
    bSkipNextHitch = false;
    bAppActive = true;
    LastHitchAt = 0.0;
    LongestHitchMs = 0.0;
    LastTickAt = 0.0;
    LoadStartedAt = 0.0;
}

void UBH_EventsModule::BindEngine()
{
    LogErrors = MakeShared<FBH_LogErrorTap>();
    GLog->AddOutputDevice(LogErrors.Get());

    PreLoadMapHandle = FCoreUObjectDelegates::PreLoadMap.AddWeakLambda(this, [this](const FString& Map)
    {
        LoadStartedAt = FPlatformTime::Seconds();
        RecordEngine(TEXT("level.load_started"), {{TEXT("map"), MapName(Map)}});
    });
    PostLoadMapHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddWeakLambda(this, [this](UWorld* World)
    {
        TArray<TPair<FString, FString>> Values;
        if (World)
        {
            Values.Add({TEXT("map"), MapName(World->GetOutermost()->GetName())});
        }
        if (LoadStartedAt > 0.0)
        {
            Values.Add({TEXT("seconds"), FString::Printf(TEXT("%.1f"), FPlatformTime::Seconds() - LoadStartedAt)});
            LoadStartedAt = 0.0;
        }
        // The engine says so with no world when the load failed.
        RecordEngine(World ? TEXT("level.loaded") : TEXT("level.load_failed"), MoveTemp(Values));
        bSkipNextHitch = true;
    });
    if (FSlateApplication::IsInitialized())
    {
        ActivationHandle = FSlateApplication::Get().OnApplicationActivationStateChanged().AddWeakLambda(this, [this](const bool bActive)
        {
            bAppActive = bActive;
            // The first frame back spans the time the window was slowed in the background.
            bSkipNextHitch = bSkipNextHitch || bActive;
            RecordEngine(bActive ? TEXT("app.focus_gained") : TEXT("app.focus_lost"), {});
        });
    }
    if (GEngine)
    {
        NetworkFailureHandle = GEngine->OnNetworkFailure().AddWeakLambda(this,
            [this](UWorld*, UNetDriver*, ENetworkFailure::Type Failure, const FString&)
            {
                // The engine's message can hold addresses: only its kind goes in.
                RecordEngine(TEXT("net.failure"), {{TEXT("type"), ENetworkFailure::ToString(Failure)}});
            });
        TravelFailureHandle = GEngine->OnTravelFailure().AddWeakLambda(this,
            [this](UWorld*, ETravelFailure::Type Failure, const FString&)
            {
                RecordEngine(TEXT("net.travel_failure"), {{TEXT("type"), ETravelFailure::ToString(Failure)}});
            });
    }
    InputDeviceHandle = IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().AddWeakLambda(this,
        [this](EInputDeviceConnectionState State, FPlatformUserId, FInputDeviceId Device)
        {
            if (State == EInputDeviceConnectionState::Connected || State == EInputDeviceConnectionState::Disconnected)
            {
                RecordEngine(State == EInputDeviceConnectionState::Connected ? TEXT("input.device_connected") : TEXT("input.device_disconnected"),
                             {{TEXT("device"), FString::FromInt(Device.GetId())}});
            }
        });
    ViewportResizedHandle = FViewport::ViewportResizedEvent.AddWeakLambda(this, [this](FViewport* Viewport, uint32)
    {
        // The game's viewport only: the editor's and the form's own are not the game's window.
        if (Viewport && GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport == Viewport)
        {
            const FIntPoint Size = Viewport->GetSizeXY();
            RecordEngine(TEXT("viewport.resized"), {{TEXT("width"), FString::FromInt(Size.X)}, {TEXT("height"), FString::FromInt(Size.Y)}},
                         FoldSeconds, FBH_EventLog::EFold::SameName);
        }
    });
}

void UBH_EventsModule::UnbindEngine()
{
    if (LogErrors.IsValid())
    {
        if (GLog)
        {
            GLog->RemoveOutputDevice(LogErrors.Get());
        }
        LogErrors.Reset();
    }
    FCoreUObjectDelegates::PreLoadMap.Remove(PreLoadMapHandle);
    FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(PostLoadMapHandle);
    if (ActivationHandle.IsValid() && FSlateApplication::IsInitialized())
    {
        FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(ActivationHandle);
    }
    if (GEngine)
    {
        GEngine->OnNetworkFailure().Remove(NetworkFailureHandle);
        GEngine->OnTravelFailure().Remove(TravelFailureHandle);
    }
    if (InputDeviceHandle.IsValid())
    {
        IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().Remove(InputDeviceHandle);
    }
    FViewport::ViewportResizedEvent.Remove(ViewportResizedHandle);
    for (FDelegateHandle* Handle : {&PreLoadMapHandle, &PostLoadMapHandle, &ActivationHandle, &NetworkFailureHandle,
                                    &TravelFailureHandle, &InputDeviceHandle, &ViewportResizedHandle})
    {
        Handle->Reset();
    }
}

bool UBH_EventsModule::Tick(float DeltaSeconds)
{
    const double Now = FPlatformTime::Seconds();
    const double Frame = LastTickAt > 0.0 ? Now - LastTickAt : DeltaSeconds;
    LastTickAt = Now;
    AddFrame(Frame, Now);
    return true;
}

void UBH_EventsModule::AddFrame(double DeltaSeconds, double Now)
{
    // The frame's log errors came before its end.
    Drain();
    const double Ms = DeltaSeconds * MillisecondsPerSecond;
    const bool bSkip = bSkipNextHitch || !bAppActive;
    bSkipNextHitch = false;
    if (!Log.IsSet() || HitchMs <= 0.0 || Ms < HitchMs || bSkip)
    {
        return;
    }
    LongestHitchMs = Now - LastHitchAt <= FoldSeconds ? FMath::Max(LongestHitchMs, Ms) : Ms;
    LastHitchAt = Now;
    FBH_GameEvent Hitch;
    Hitch.Time = Now;
    Hitch.Name = TEXT("frame.hitch");
    Hitch.Values = {{TEXT("ms"), FString::FromInt(FMath::RoundToInt(LongestHitchMs))}};
    Hitch.Source = EBH_EventSource::Engine;
    Log->Add(MoveTemp(Hitch), FoldSeconds, FBH_EventLog::EFold::SameName);
}

void UBH_EventsModule::Drain()
{
    if (!Log.IsSet() || !LogErrors.IsValid())
    {
        return;
    }
    for (const TPair<FName, double>& Error : LogErrors->Take())
    {
        FBH_GameEvent Event;
        Event.Time = Error.Value;
        Event.Name = TEXT("log.error");
        Event.Values = {{TEXT("category"), Error.Key.ToString()}};
        Event.Source = EBH_EventSource::Engine;
        Log->Add(MoveTemp(Event), FoldSeconds);
    }
}

void UBH_EventsModule::RecordEngine(const TCHAR* Name, TArray<TPair<FString, FString>> Values, double InFoldSeconds, FBH_EventLog::EFold Fold)
{
    if (!Log.IsSet())
    {
        return;
    }
    // Errors written before this event go in first.
    Drain();
    FBH_GameEvent Event;
    Event.Time = FPlatformTime::Seconds();
    Event.Name = Name;
    Event.Values = MoveTemp(Values);
    Event.Source = EBH_EventSource::Engine;
    Log->Add(MoveTemp(Event), InFoldSeconds, Fold);
}

bool UBH_EventsModule::RecordGameEvent(const FString& Name, const TMap<FString, FString>& Values, TOptional<FVector> Location)
{
    // The log is the game thread's: an event from another thread would race the frame's.
    if (!IsInGameThread())
    {
        UE_LOG(LogBetaHub, Error, TEXT("Event '%s' was recorded off the game thread; record events on the game thread. The event is not recorded."), *Name);
        return false;
    }
    // Checked even while the module is off, so a developer sees a bad event before switching the module on.
    const FString NameError = FBH_EventLog::CheckName(Name);
    if (!NameError.IsEmpty())
    {
        UE_LOG(LogBetaHub, Error, TEXT("'%s' cannot name an event: %s. The event is not recorded."), *Name, *NameError);
        return false;
    }
    if (Values.Num() > FBH_EventLog::MaxValues)
    {
        UE_LOG(LogBetaHub, Error, TEXT("Event '%s' has %d values; an event takes %d values at most. The event is not recorded."),
            *Name, Values.Num(), FBH_EventLog::MaxValues);
        return false;
    }
    FBH_GameEvent Event;
    for (const TPair<FString, FString>& Value : Values)
    {
        const FString KeyError = FBH_EventLog::CheckName(Value.Key);
        if (!KeyError.IsEmpty())
        {
            UE_LOG(LogBetaHub, Error, TEXT("'%s' cannot name a value of event '%s': %s. The event is not recorded."), *Value.Key, *Name, *KeyError);
            return false;
        }
        if (Value.Value.Len() > FBH_EventLog::MaxValueChars)
        {
            UE_LOG(LogBetaHub, Error, TEXT("Value '%s' of event '%s' has %d characters; a value takes %d characters at most. The event is not recorded."),
                *Value.Key, *Name, Value.Value.Len(), FBH_EventLog::MaxValueChars);
            return false;
        }
        Event.Values.Add({Value.Key, Value.Value});
    }
    if (Location.IsSet() && !(FMath::IsFinite(Location->X) && FMath::IsFinite(Location->Y) && FMath::IsFinite(Location->Z)))
    {
        UE_LOG(LogBetaHub, Error, TEXT("The location of event '%s' is not a place in the world (%s). The event is not recorded."),
            *Name, *Location->ToString());
        return false;
    }
    if (!Log.IsSet())
    {
        return false;
    }
    Drain();
    Event.Time = FPlatformTime::Seconds();
    Event.Name = Name;
    Event.Location = Location;
    Event.Source = EBH_EventSource::Game;
    Log->Add(MoveTemp(Event));
    return true;
}

void UBH_EventsModule::OnFormOpened()
{
    // The errors written in the frame the form opened in, too.
    Drain();
    FrozenAt = FPlatformTime::Seconds();
    Frozen = Log.IsSet() ? Log->Window(FrozenAt) : TArray<FBH_GameEvent>();
}

void UBH_EventsModule::AddAttachments(TArray<FBH_ReportAttachment>& OutRows) const
{
    if (Frozen.Num() == 0)
    {
        return;
    }
    FBH_ReportAttachment Row;
    Row.Id = RowId;
    Row.Name = LOCTEXT("Events", "Events");
    Row.Meta = FText::Format(LOCTEXT("EventsMeta", "{0}|plural(one=1 event,other={0} events)"), Frozen.Num());
    Row.Kind = EBH_AttachmentKind::File;
    Row.UploadName = BH_EventsReport::UploadName();
    OutRows.Add(Row);
}

FString UBH_EventsModule::PreviewText(const FString& InRowId) const
{
    return InRowId == RowId ? BH_EventsReport::Preview(Frozen, FrozenAt) : FString();
}

void UBH_EventsModule::Collect(const TSet<FString>& IncludedRows, FBH_OnModuleCollected Done)
{
    FBH_ModuleContribution Contribution;
    if (!IncludedRows.Contains(RowId) || Frozen.Num() == 0)
    {
        Done(MoveTemp(Contribution));
        return;
    }
    // Unique on disk per report: an earlier report may still be uploading its own. BetaHub knows it by its UploadName.
    const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(),
        FString::Printf(TEXT("BH_Events_%s.json"), *FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8)));
    if (FFileHelper::SaveStringToFile(BH_EventsReport::Json(Frozen, FrozenAt), *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        TArray<FBH_ReportAttachment> Rows;
        AddAttachments(Rows);
        FBH_ReportAttachment File = Rows[0];
        File.FilePath = Path;
        File.bRemoveAfterUpload = true;
        Contribution.Attachments.Add(File);
    }
    else
    {
        UE_LOG(LogBetaHub, Warning, TEXT("Could not write %s; the report goes without its events."), *Path);
    }
    Done(MoveTemp(Contribution));
}

#undef LOCTEXT_NAMESPACE
