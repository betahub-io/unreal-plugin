// Copyright (c) 2024-2026 Upsoft sp. z o. o.
#pragma once

#include "CoreMinimal.h"
#include "UObject/NoExportTypes.h"
#include "BH_ReportFormWidget.h"
#include "BH_PopupWidget.h"
#include "BH_InputModeRestore.h"
#include "BH_Theme.h"
#include "BH_PluginSettings.generated.h"

// Which encoder produces the recorded video.
UENUM(BlueprintType)
enum class EBH_VideoEncoderBackend : uint8
{
    // Use the GPU hardware encoder when it is available on this machine, otherwise fall back to FFmpeg.
    Auto      UMETA(DisplayName = "Auto (hardware if available, else FFmpeg)"),
    // Always use the bundled FFmpeg (CPU) encoder. Works on every GPU/platform.
    FFmpeg    UMETA(DisplayName = "FFmpeg (CPU)"),
    // Always use the GPU hardware encoder (NVIDIA/AMD, Windows). Falls back to FFmpeg if it cannot start.
    Hardware  UMETA(DisplayName = "Hardware (GPU - NVIDIA/AMD)")
};

// When the report form confirms a submission and lets the player return to the game. Mirrors the Unity
// plugin's MediaUploadType.
UENUM(BlueprintType)
enum class EBH_MediaUploadMode : uint8
{
    // Confirm and close the form as soon as the draft is created on BetaHub; the media upload and publish
    // finish detached in the background. The player is back in the game in ~1 round-trip instead of waiting
    // for the whole upload+publish (~15s on projects with heavy server-side processing). A backend
    // safety-net republishes the draft if the client's publish call is lost.
    UploadInBackground UMETA(DisplayName = "Upload in background (confirm on draft, keep playing)"),
    // Keep the form open with "Submitting..." until the media has fully uploaded and the issue is published,
    // then show the result. The original (pre-1.7) behavior.
    WaitForUpload      UMETA(DisplayName = "Wait for upload (block until fully submitted)")
};

// How the network module measures ping times. Mirrors the Unity plugin's PingMethod.
UENUM(BlueprintType)
enum class EBH_PingMethod : uint8
{
    ICMP,
    HTTP
};

UCLASS(Config=Game, defaultconfig)
class BETAHUBBUGREPORTER_API UBH_PluginSettings : public UObject
{
    GENERATED_BODY()

public:
	UBH_PluginSettings();

    UPROPERTY(EditAnywhere, Config, Category="Settings", 
        meta=(ToolTip="The API endpoint for submitting bug reports."))
    FString ApiEndpoint;

    UPROPERTY(EditAnywhere, Config, Category="Settings", 
        meta=(ToolTip="The Project ID of your project on BetaHub. You can find this on the project settings page on BetaHub."))
    FString ProjectId;

    UPROPERTY(EditAnywhere, Config, Category="Settings", 
        meta=(ToolTip="Required. The Project token for authentication. Should start with 'tkn-' and can be found under Project -> Integrations -> Auth Tokens."))
    FString ProjectToken;

    UPROPERTY(EditAnywhere, Config, Category="Settings", 
        meta=(ToolTip="Optional release label for bug reports. If set, all bug reports will include this label. If the release doesn't exist on BetaHub, it will be created automatically."))
    FString ReleaseLabel;

    UPROPERTY(EditAnywhere, Config, Category="Settings", 
        meta=(ToolTip="This will spawn the background service on game startup, which will record the game session in the background. Disable if you're planning to start it manually using the Manager class."))
    bool bSpawnBackgroundServiceOnStartup;

    UPROPERTY(EditAnywhere, Config, Category="Settings",
        meta=(ToolTip="Enable or disable the shortcut key to open the bug report form."))
    bool bEnableShortcut;

    UPROPERTY(EditAnywhere, Config, Category="Settings", 
        meta=(ToolTip="The shortcut key to open the bug report form."))
    FKey ShortcutKey;

    UPROPERTY(EditAnywhere, Config, Category="Settings", 
        meta=(ToolTip="The maximum number of frames per second (FPS) to record in the bug report video."))
    int32 MaxRecordedFrames;

    UPROPERTY(EditAnywhere, Config, Category="Settings", 
        meta=(ToolTip="The maximum duration of the bug report video (in seconds)."))
    int32 MaxRecordingDuration;

    UPROPERTY(EditAnywhere, Config, Category="Settings", 
        meta=(ToolTip="The maximum width of the recorded bug report video. The video will be scaled down if the viewport width exceeds this value."))
    int32 MaxVideoWidth;

    UPROPERTY(EditAnywhere, Config, Category="Settings",
        meta=(ToolTip="The maximum height of the recorded bug report video. The video will be scaled down if the viewport height exceeds this value."))
    int32 MaxVideoHeight;

    UPROPERTY(EditAnywhere, Config, Category="Settings",
        meta=(ToolTip="How the game's input mode is restored after the bug report form or popup closes. 'Auto' (the default) snapshots the game's real mouse capture/lock/cursor state when the report opens and restores exactly that on close - correct for almost every game with no setup. Override with 'Game and UI' (cursor-driven / click-drag games) or 'Game Only' (FPS-style games that capture the mouse) only if your game manages input in an unusual way that Auto cannot restore."))
    EBH_InputModeRestore RestoreInputMode;

    UPROPERTY(EditAnywhere, Config, Category="Debug",
        meta=(ToolTip="Developer aid: fills the feedback form with sample text when it opens, so you do not have to type anything to test a submission. Has no effect in Shipping builds - the code is compiled out - but any report submitted with this on is still a real report on BetaHub."))
    bool bDebugPrefillForm;

    // True only when the plugin was built with hardware-encode support (BETAHUB_HWENCODE=1). Set in the
    // constructor; drives EditConditionHides on VideoEncoderBackend so the backend picker is absent
    // entirely from builds where every option would resolve to FFmpeg anyway.
    //
    // This is a runtime flag rather than an #if around the UPROPERTY on purpose: UnrealHeaderTool only
    // understands a fixed set of macros (WITH_EDITOR, WITH_EDITORONLY_DATA, CPP, ...) and silently SKIPS
    // the body of any #if it does not recognise. Guarding the property with #if WITH_BETAHUB_HWENCODE
    // would therefore strip its reflection - no Config persistence, no settings row - in exactly the
    // hardware-enabled build that needs it. See UhtHeaderFileParser.cs, UhtCompilerDirective.Unrecognized.
    UPROPERTY(Transient)
    bool bHardwareEncodeSupported;

    UPROPERTY(EditAnywhere, Config, Category="Settings",
        meta=(EditCondition="bHardwareEncodeSupported", EditConditionHides,
              ToolTip="Which encoder produces the recorded video. FFmpeg (CPU) works everywhere. Hardware (GPU, NVIDIA/AMD on Windows) offloads encoding off the CPU. Auto uses hardware when available and falls back to FFmpeg otherwise; both fall back to FFmpeg if the GPU encoder cannot start."))
    EBH_VideoEncoderBackend VideoEncoderBackend;

    UPROPERTY(EditAnywhere, Config, Category="Settings",
        meta=(ToolTip="How the report form confirms a submission. 'Upload in background' (default) confirms and closes as soon as the draft is created on BetaHub, then finishes the media upload and publish detached, so the player returns to the game quickly - recommended for projects where submitting takes several seconds. 'Wait for upload' keeps the form open until everything has uploaded and published (the original behavior)."))
    EBH_MediaUploadMode MediaUploadMode;

    UPROPERTY(EditAnywhere, Config, Category="Settings",
        meta=(ToolTip="The path to the widget that will be used to display the bug report form."))
    TSubclassOf<UBH_ReportFormWidget> ReportFormWidgetClass;

    UPROPERTY(EditAnywhere, Config, Category="Settings", 
        meta=(ToolTip="The path to the widget that will be used to display the popup messages."))
    TSubclassOf<UBH_PopupWidget> PopupWidgetClass;

    UPROPERTY(EditAnywhere, Config, Category="Settings",
        meta=(DisplayName="Report Form Z Order", ToolTip="Viewport layer of the report form. High, so a report opened from a menu shows over it; the form's popups and upload toast go one layer above."))
    int32 ReportFormZOrder;

    UPROPERTY(EditAnywhere, Config, Category="Report Widget",
        meta=(ToolTip="Colours of the report widget. Ignored when a Theme Asset is set."))
    EBH_BuiltInTheme Theme;

    UPROPERTY(EditAnywhere, Config, Category="Report Widget",
        meta=(ToolTip="Your studio's colours: an accent and a neutral tint, from which the widget derives a full, contrast-checked theme. Create one with Add > Miscellaneous > Data Asset > BH_ThemeAsset. Overrides Theme."))
    TSoftObjectPtr<UBH_ThemeAsset> ThemeAsset;

    UPROPERTY(EditAnywhere, Config, Category="Report Widget",
        meta=(ToolTip="Players must accept your terms of bug reporting before they can send a report."))
    bool bRequireTermsAcceptance;

    UPROPERTY(EditAnywhere, Config, Category="Report Widget",
        meta=(EditCondition="bRequireTermsAcceptance", ToolTip="Opened by Read terms on the report widget."))
    FString TermsUrl;

    UPROPERTY(EditAnywhere, Config, Category="Report Widget",
        meta=(ClampMin="1", ToolTip="Shortest bug description the widget sends while your BetaHub project's own minimum is unknown. The widget reads the project's minimum when it opens; until then, or if the project does not reveal it, this applies. BetaHub's default is 50; a project that does not check descriptions takes any length, so set 1 there."))
    int32 BugMinLength;

    UPROPERTY(EditAnywhere, Config, Category="Report Widget",
        meta=(ClampMin="1", ToolTip="Shortest suggestion the widget sends while your BetaHub project's own minimum is unknown. The widget reads the project's minimum when it opens; until then, or if the project does not reveal it, this applies. BetaHub's default is 80."))
    int32 SuggestionMinLength;

    UPROPERTY(EditAnywhere, Config, Category="Privacy",
        meta=(DisplayName="Ask For Email",
              ToolTip="Once a bug report is sent, the report form offers a field for the player's email, to hear when the bug is fixed. Off: the form shows no such field and the plugin sends no email address. The game can switch it with Set Ask For Email on the BH Game Instance Subsystem, which wins, or a run with -BetaHubAskForEmail=false (or true)."))
    bool bAskForEmail;

    UPROPERTY(EditAnywhere, Config, Category="Privacy",
        meta=(ToolTip="The screenshot starts ticked in the report form. Off: it starts unticked, in the previous form too, and is sent only if the player ticks it."))
    bool bIncludeScreenshotByDefault;

    UPROPERTY(EditAnywhere, Config, Category="Privacy",
        meta=(ToolTip="The gameplay video starts ticked in the report form. Off: it starts unticked, in the previous form too, and is sent only if the player ticks it. The game is recorded either way, on this machine, so that the player can tick it."))
    bool bIncludeVideoByDefault;

    UPROPERTY(EditAnywhere, Config, Category="Privacy",
        meta=(ToolTip="The game log starts ticked in the report form. Off: it starts unticked, in the previous form too, and is sent only if the player ticks it."))
    bool bIncludeGameLogByDefault;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Hardware",
        meta=(DisplayName="Enable Hardware Module",
              ToolTip="Record how hard the machine works while the game runs (frame rate and frame times, CPU, GPU, RAM, video memory, I/O), once a second, for as long as the gameplay video. A bug report gets the seconds before its form opened (row Performance): a summary in the custom field 'performance' and every second in betahub-performance-v1.json, for BetaHub's view. Row Device sends the machine (CPU, GPU, RAM, OS), which BetaHub adds as the report's device. The player can leave either out. With Record Performance off, only row Device. Module id: hardware."))
    bool bEnableHardwareModule;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Hardware",
        meta=(DisplayName="Record Performance", EditCondition="bEnableHardwareModule",
              ToolTip="Record how hard the machine works, once a second (row Performance: the custom field 'performance' and betahub-performance-v1.json). Off: the module samples nothing, not even on this machine, and offers only row Device (CPU, GPU, RAM, OS). The game can switch it with Set Record Performance on the BH Game Instance Subsystem, which wins, or a run with -BetaHubRecordPerformance=false (or true)."))
    bool bRecordPerformance;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Events",
        meta=(DisplayName="Enable Events Module",
              ToolTip="Keep the game's recent events in memory: the engine's, as the plugin sees them (level loads, hitches, errors in the log, network failures, window focus, input devices, window size), and the game's own (Record Event on the BH Game Instance Subsystem). Nothing leaves the machine until a bug report is sent: it gets the events before its form opened in betahub-events-v1.json (row Events), which the player can leave out. Module id: events."))
    bool bEnableEventsModule;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Events",
        meta=(EditCondition="bEnableEventsModule",
              ToolTip="Record the engine's events as the plugin sees them: level loads, hitches, errors in the log (their category, never their text), network failures, window focus, input devices connected or disconnected, and the window's size. Off: only the game's own events."))
    bool bRecordEngineEvents;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Events",
        meta=(EditCondition="bEnableEventsModule", ClampMin="10", ClampMax="1000", ToolTip="The most events kept; past it, the oldest go."))
    int32 EventsMaxCount;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Events",
        meta=(EditCondition="bEnableEventsModule", ClampMin="10", ToolTip="How many seconds of events are kept; older ones go."))
    float EventsMaxSeconds;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Events",
        meta=(EditCondition="bEnableEventsModule && bRecordEngineEvents", ClampMin="0",
              ToolTip="A frame at least this long, in milliseconds, is recorded as a hitch. 0: no hitches."))
    float HitchThresholdMs;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Network",
        meta=(DisplayName="Enable Network Module",
              ToolTip="Measure ping times to BetaHub, and send the player's country and network provider, as the Unity plugin's latency and geolocation providers do: custom fields 'latency', 'country' and 'asn'. The player can leave each out. Module id: network."))
    bool bEnableNetworkModule;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Network",
        meta=(ToolTip="ICMP pings the hosts below, and switches to HTTP when every host fails three times in a row. HTTP times requests to the HTTP endpoint."))
    EBH_PingMethod PingMethod;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Network",
        meta=(ToolTip="Hosts pinged over ICMP, all at once in each round."))
    TArray<FString> PingHosts;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Network",
        meta=(ToolTip="Timed for HTTP pings. Its response headers also give the player's country and network provider."))
    FString PingHttpEndpoint;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Network",
        meta=(ClampMin="1", ClampMax="20", ToolTip="Ping rounds while the report form is open, or the fewest results a report has in continuous mode."))
    int32 PingCount;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Network",
        meta=(ToolTip="Ping in the background while the game runs, not only while the report form is open."))
    bool bPingContinuously;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Network",
        meta=(EditCondition="bPingContinuously", ClampMin="1", ToolTip="Seconds between background pings."))
    float PingIntervalSeconds;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Network",
        meta=(ToolTip="Send the player's country (custom field 'country'). Asked from the HTTP endpoint only when the player sends a report with Location left in."))
    bool bSendCountry;

    UPROPERTY(EditAnywhere, Config, Category="Modules|Network",
        meta=(ToolTip="Send the player's network provider (custom field 'asn'). Asked from the HTTP endpoint only when the player sends a report with Location left in."))
    bool bSendNetworkProvider;

    /** The colours the report widget uses: the theme asset when set, otherwise the built-in theme. */
    FBH_ThemeColors ResolveTheme() const;

    virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent);

private:
    void ValidateSettings();
};