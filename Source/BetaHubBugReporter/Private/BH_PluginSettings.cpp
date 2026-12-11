// Copyright (c) 2024-2026 Upsoft sp. z o. o.


#include "BH_PluginSettings.h"
#include "BH_Log.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
    /** BetaHub's default minimum description lengths, for bugs and for feature requests. */
    constexpr int32 DefaultBugMinLength = 50;
    constexpr int32 DefaultSuggestionMinLength = 80;
    /** Over the menus of a typical UMG or CommonUI game. */
    constexpr int32 DefaultReportFormZOrder = 10000;
    /** The Unity plugin's LatencyProvider defaults. */
    const TCHAR* const DefaultPingHost = TEXT("ping.betahub.io");
    const TCHAR* const DefaultPingHttpEndpoint = TEXT("https://ping.betahub.io/ping.txt");
    constexpr int32 DefaultPingCount = 10;
    constexpr float DefaultPingIntervalSeconds = 15.0f;
    /** The events module keeps about ten minutes, at most 300 events. */
    constexpr int32 DefaultEventsMaxCount = 300;
    constexpr float DefaultEventsMaxSeconds = 600.0f;
    /** A quarter of a second: a stall a player notices. */
    constexpr float DefaultHitchThresholdMs = 250.0f;
}

UBH_PluginSettings::UBH_PluginSettings()
{
    // Set default values
    ApiEndpoint = TEXT("https://app.betahub.io");
    ProjectId = TEXT("pr-5287510306");
    ProjectToken = TEXT("tkn-15e6fbc1470613d5cfd2199edbde52157379b8c6dcd365441eabf8fea62d76a7");
    bSpawnBackgroundServiceOnStartup = true;
    bEnableShortcut = true;
    ShortcutKey = EKeys::F12;
    MaxRecordedFrames = 30;
    MaxRecordingDuration = 60;
    MaxVideoWidth = 2000;
    MaxVideoHeight = 1200;
    bDebugPrefillForm = false;

    // Default to Auto: snapshot the game's real mouse capture/lock/cursor state when the report opens
    // and restore exactly that when it closes, so the game ends up where it started with no config. The
    // GameOnly / GameAndUI values are explicit overrides for games the Auto heuristic cannot serve.
    RestoreInputMode = EBH_InputModeRestore::Auto;

    // Default to FFmpeg (unchanged, universal behavior). Switch to Auto/Hardware to offload encoding to
    // the GPU where available; Auto/Hardware always fall back to FFmpeg if the GPU encoder cannot start.
    VideoEncoderBackend = EBH_VideoEncoderBackend::FFmpeg;

    // Default to background upload: confirm + close on draft creation and finish the upload/publish
    // detached, so reporters are not held on "Submitting..." for the several seconds server-side
    // processing can take. Existing integrators get this on update (see the 1.7 release notes); set
    // WaitForUpload to keep the original blocking behavior.
    MediaUploadMode = EBH_MediaUploadMode::UploadInBackground;

    // The backend picker only appears when the plugin can actually honour it. In a stock build every
    // hardware path is compiled out, so offering "Hardware (GPU)" would silently do nothing.
    bHardwareEncodeSupported = (WITH_BETAHUB_HWENCODE != 0);

    Theme = EBH_BuiltInTheme::Dark;
    bRequireTermsAcceptance = false;
    BugMinLength = DefaultBugMinLength;
    SuggestionMinLength = DefaultSuggestionMinLength;
    ReportFormZOrder = DefaultReportFormZOrder;

    // As before these settings existed: the form asks for an email and sends what the player leaves ticked.
    bAskForEmail = true;
    bIncludeScreenshotByDefault = true;
    bIncludeVideoByDefault = true;
    bIncludeGameLogByDefault = true;

    // Hardware load is the game's own; where the player is, is the player's: that module is opt-in.
    bEnableHardwareModule = true;
    bRecordPerformance = true;
    bEnableNetworkModule = false;
    // What the player did is the player's: the events module is opt-in, as the network module is.
    bEnableEventsModule = false;
    bRecordEngineEvents = true;
    EventsMaxCount = DefaultEventsMaxCount;
    EventsMaxSeconds = DefaultEventsMaxSeconds;
    HitchThresholdMs = DefaultHitchThresholdMs;
    PingMethod = EBH_PingMethod::ICMP;
    PingHosts = { DefaultPingHost };
    PingHttpEndpoint = DefaultPingHttpEndpoint;
    PingCount = DefaultPingCount;
    bPingContinuously = false;
    PingIntervalSeconds = DefaultPingIntervalSeconds;
    bSendCountry = true;
    bSendNetworkProvider = true;

    // The report screen is the default; the classic form stays selectable. Both are found here, so
    // both are cooked into a game whichever it uses, and the classic form is the fallback should
    // the report screen fail to load.
    static ConstructorHelpers::FClassFinder<UBH_ReportFormWidget> WidgetClassFinder1(TEXT("/BetaHubBugReporter/BH_ReportScreen"));
    static ConstructorHelpers::FClassFinder<UBH_ReportFormWidget> ClassicFormFinder(TEXT("/BetaHubBugReporter/BugReportForm"));
    static ConstructorHelpers::FClassFinder<UBH_PopupWidget> WidgetClassFinder2(TEXT("/BetaHubBugReporter/BugReportFormPopup"));

    if (WidgetClassFinder1.Succeeded())
    {
        ReportFormWidgetClass = WidgetClassFinder1.Class;
    }
    else if (ClassicFormFinder.Succeeded())
    {
        ReportFormWidgetClass = ClassicFormFinder.Class;
        UE_LOG(LogBetaHub, Error, TEXT("The report screen (/BetaHubBugReporter/BH_ReportScreen) could not be loaded; using the classic report form."));
    }
    else
    {
        UE_LOG(LogBetaHub, Error, TEXT("Failed to find widget class at specified path."));
    }

    if (WidgetClassFinder2.Succeeded())
    {
        PopupWidgetClass = WidgetClassFinder2.Class;
    }
    else
    {
        UE_LOG(LogBetaHub, Error, TEXT("Failed to find widget class at specified path."));
    }

    ValidateSettings();
}

void UBH_PluginSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
    ValidateSettings();
}

void UBH_PluginSettings::ValidateSettings()
{
    if (ProjectToken.IsEmpty())
    {
        UE_LOG(LogBetaHub, Warning, TEXT("ProjectToken is not set. Bug reports and suggestions will not be submitted until a valid token is configured."));
    }

    if (MaxVideoWidth < 512)
    {
        MaxVideoWidth = 512;
    }

    if (MaxVideoHeight < 512)
    {
        MaxVideoHeight = 512;
    }
}
FBH_ThemeColors UBH_PluginSettings::ResolveTheme() const
{
    if (const UBH_ThemeAsset* Asset = ThemeAsset.LoadSynchronous())
    {
        return Asset->ToColors();
    }
    return BH_ThemeRecipe::BuiltIn(Theme);
}
