// Copyright (c) 2024-2026 Upsoft sp. z o. o.
#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "BH_EventLog.h"
#include "BH_ReportModule.h"
#include "BH_EventsModule.generated.h"

class FBH_LogErrorTap;

/**
 * Keeps the game's recent events in memory: the engine's, as the plugin sees them (level loads,
 * hitches, errors in the log, network failures, window focus, input devices, window size), and the
 * game's own (UBH_GameInstanceSubsystem::RecordEvent). Nothing leaves the machine until a bug report
 * is sent: it gets the minutes before its form opened in betahub-events-v1.json (row Events).
 */
UCLASS()
class UBH_EventsModule : public UBH_ReportModule
{
    GENERATED_BODY()

public:
    static const FName Id;
    static const FString RowId;

    virtual void BeginDestroy() override;

    virtual FName GetModuleId() const override { return Id; }
    virtual bool IsEnabledByDefault() const override;
    virtual void Start() override;
    virtual void Stop() override;
    virtual void OnFormOpened() override;
    virtual void AddAttachments(TArray<FBH_ReportAttachment>& OutRows) const override;
    virtual FString PreviewText(const FString& InRowId) const override;
    virtual void Collect(const TSet<FString>& IncludedRows, FBH_OnModuleCollected Done) override;

    /**
     * A game's own event, kept while the module runs. Refused, with an error in the log saying why, when its
     * name or values break FBH_EventLog's limits or its location is not finite (checked even while the module
     * does not run), or when it comes from another thread than the game's. False too while the module does not run.
     */
    bool RecordGameEvent(const FString& Name, const TMap<FString, FString>& Values, TOptional<FVector> Location);

    /** One frame of play, as the module's ticker sees it; public for tests, which have no frames of their own. */
    void AddFrame(double DeltaSeconds, double Now);

    /** Takes in the errors written to the log, from any thread, since it last ran; public for tests. */
    void Drain();

private:
    bool Tick(float DeltaSeconds);
    void RecordEngine(const TCHAR* Name, TArray<TPair<FString, FString>> Values, double FoldSeconds = 0.0,
                      FBH_EventLog::EFold Fold = FBH_EventLog::EFold::SameValues);
    void BindEngine();
    void UnbindEngine();

    TOptional<FBH_EventLog> Log;
    TSharedPtr<FBH_LogErrorTap> LogErrors;
    FTSTicker::FDelegateHandle TickerHandle;
    FDelegateHandle PreLoadMapHandle;
    FDelegateHandle PostLoadMapHandle;
    FDelegateHandle ActivationHandle;
    FDelegateHandle NetworkFailureHandle;
    FDelegateHandle TravelFailureHandle;
    FDelegateHandle InputDeviceHandle;
    FDelegateHandle ViewportResizedHandle;
    double LoadStartedAt = 0.0;
    double HitchMs = 0.0;
    /** The frame after a map loaded spans the load, the first after the focus came back the slowed background: no hitch. A window in the background is slowed on purpose: no hitches. */
    bool bSkipNextHitch = false;
    bool bAppActive = true;
    /** A run of hitches within a second is one event, with the longest. */
    double LastHitchAt = 0.0;
    double LongestHitchMs = 0.0;
    /** The module times frames itself: the engine's delta is fixed under a fixed time step. */
    double LastTickAt = 0.0;

    /** The minutes before the form opened, kept for the report. */
    TArray<FBH_GameEvent> Frozen;
    double FrozenAt = 0.0;
};
