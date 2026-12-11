// Copyright (c) 2024-2026 Upsoft sp. z o. o.
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "BH_CustomFields.h"
#include "BH_ReportFormWidget.h"
#include "BH_GameInstanceSubsystem.generated.h"

class UBH_Manager;
class UBH_ReportModule;
class UBH_ReportModules;

/** What a report is about, for code that adds custom fields to it. */
struct BETAHUBBUGREPORTER_API FBH_CustomFieldContext
{
    EBH_ReportType Type = EBH_ReportType::Bug;
    /** As the form sends it: the report form trims it, the previous form does not. */
    FString Description;
};

/** Returns a custom field's value at the moment a report is sent. An empty value leaves the field out. */
DECLARE_DELEGATE_RetVal(FBH_CustomFieldValue, FBH_CustomFieldProvider);
/** Blueprint version of FBH_CustomFieldProvider, for a single value. */
DECLARE_DYNAMIC_DELEGATE_RetVal(FString, FBH_CustomFieldProviderDynamic);
/** A report's custom fields by key. */
using FBH_CustomFieldMap = TMap<FString, FBH_CustomFieldValue>;
/** The last word on a report's custom fields, after the set values and the providers. Handlers run in no particular order. */
DECLARE_MULTICAST_DELEGATE_TwoParams(FBH_OnBuildCustomFields, const FBH_CustomFieldContext& /*Context*/, FBH_CustomFieldMap& /*Fields*/);

/**
 * BetaHub for one game instance: open the report form from anywhere, and add your own
 * data to every bug report. In Blueprint: Get BH Game Instance Subsystem; in C++:
 * UBH_GameInstanceSubsystem::Get(this).
 *
 * Custom fields go with bug reports, not with suggestions. Text fields are created on
 * BetaHub when first sent; select and boolean fields must exist in your project's settings,
 * and a select value BetaHub does not know makes it refuse the whole report.
 */
UCLASS()
class BETAHUBBUGREPORTER_API UBH_GameInstanceSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    /**
     * The subsystem of the game instance WorldContextObject belongs to; null without one (e.g. an
     * editor world outside Play In Editor). A dedicated server has one, but runs no BetaHub service.
     */
    static UBH_GameInstanceSubsystem* Get(const UObject* WorldContextObject);

    /**
     * Open the report form, from a menu, a store or a pause screen as well as in play. Works
     * whether or not the shortcut key is enabled. Returns the form already open, if any;
     * null when no BetaHub service runs in this game instance.
     */
    UFUNCTION(BlueprintCallable, Category = "BetaHub")
    UBH_ReportFormWidget* OpenReportForm(bool bTryCaptureMouse = true);

    /** Send Value with every bug report from now on: text, a single-select option, or "1"/"0" for a boolean. */
    UFUNCTION(BlueprintCallable, Category = "BetaHub|Custom Fields")
    void SetCustomField(const FString& Name, const FString& Value);

    /** Send Values with every bug report from now on, for a multi-select field. */
    UFUNCTION(BlueprintCallable, Category = "BetaHub|Custom Fields")
    void SetCustomFieldValues(const FString& Name, const TArray<FString>& Values);

    UFUNCTION(BlueprintCallable, Category = "BetaHub|Custom Fields")
    void RemoveCustomField(const FString& Name);

    /**
     * Ask Provider for the field's value each time a bug report is sent. Bind it with
     * CreateUObject or CreateWeakLambda: once its object is gone it is skipped. A provider
     * wins over a value set with SetCustomField under the same name.
     */
    void RegisterCustomFieldProvider(const FString& Name, FBH_CustomFieldProvider Provider);

    /** Blueprint: ask Provider for the field's value each time a bug report is sent. */
    UFUNCTION(BlueprintCallable, Category = "BetaHub|Custom Fields", meta = (DisplayName = "Register Custom Field Provider"))
    void RegisterCustomFieldProviderDynamic(const FString& Name, FBH_CustomFieldProviderDynamic Provider);

    UFUNCTION(BlueprintCallable, Category = "BetaHub|Custom Fields")
    void UnregisterCustomFieldProvider(const FString& Name);

    /** The custom fields a report sends now: set values, then providers, then OnBuildCustomFields. None for a suggestion. */
    TMap<FString, FBH_CustomFieldValue> CollectCustomFields(const FBH_CustomFieldContext& Context) const;

    /** CollectCustomFields of the game instance WorldContextObject belongs to; none without one. */
    static TMap<FString, FBH_CustomFieldValue> CustomFieldsFor(const UObject* WorldContextObject, const FBH_CustomFieldContext& Context);

    FBH_OnBuildCustomFields OnBuildCustomFields;

    /**
     * Switch a report module on or off in this game instance, whatever Project Settings and the
     * command line say: "hardware" (machine load) or "network" (ping times and location).
     */
    UFUNCTION(BlueprintCallable, Category = "BetaHub|Modules")
    void SetModuleEnabled(FName ModuleId, bool bEnabled);

    /** Whether a report module runs while the BetaHub service runs. False for an unknown module. */
    UFUNCTION(BlueprintPure, Category = "BetaHub|Modules")
    bool IsModuleEnabled(FName ModuleId) const;

    /**
     * Offer the email field once a bug report is sent, or not, in this game instance, whatever
     * Project Settings (Ask For Email) and the command line say. Off, the plugin sends no email address.
     * Read as each report is sent.
     */
    UFUNCTION(BlueprintCallable, Category = "BetaHub|Privacy")
    void SetAskForEmail(bool bAsk);

    /** Whether the report form offers the email field: the game's choice, else the command line's, else Project Settings'. */
    UFUNCTION(BlueprintPure, Category = "BetaHub|Privacy")
    bool IsAskingForEmail() const;

    /** The choice of the game instance WorldContextObject belongs to, if it made one; else the command line's; else bProjectSetting. */
    static bool AsksForEmail(const UObject* WorldContextObject, bool bProjectSetting);

    /** The command line switch that decides it for a run: -BetaHubAskForEmail=false. */
    static const TCHAR* AskForEmailSwitch;

    /** The choice AskForEmailSwitch makes on CommandLine: true, false, 1 or 0, in any case. Unset without it, or with another value, which logs a warning. */
    static TOptional<bool> AskForEmailOnCommandLine(const TCHAR* CommandLine);

    /**
     * Let the hardware module record performance (row Performance), or not, in this game instance, whatever
     * Project Settings (Record Performance) and the command line say. Off, it samples nothing and offers only
     * row Device. Takes effect at once: switched off, the module stops sampling and drops what it had.
     */
    UFUNCTION(BlueprintCallable, Category = "BetaHub|Modules")
    void SetRecordPerformance(bool bRecord);

    /** Whether the hardware module records performance: the game's choice, else the command line's, else Project Settings'. */
    UFUNCTION(BlueprintPure, Category = "BetaHub|Modules")
    bool IsRecordingPerformance() const;

    /** Whether to record performance without a game instance: the command line's choice, else Project Settings'. */
    static bool IsRecordingPerformanceByDefault();

    /** The command line switch that decides it for a run: -BetaHubRecordPerformance=false. */
    static const TCHAR* RecordPerformanceSwitch;

    /** The choice RecordPerformanceSwitch makes on CommandLine, read as AskForEmailOnCommandLine reads its switch. */
    static TOptional<bool> RecordPerformanceOnCommandLine(const TCHAR* CommandLine);

    /**
     * Record one of the game's own events for the events module: kept in memory, and sent only with a bug
     * report. Name and value keys take the letters a-z and A-Z, digits, '.', '_' and '-' (48 at most); an event takes 8
     * values at most, of up to 64 characters each. False while the events module does not run, or for an event
     * that breaks the limits, which the log then names, even with the module off. Call it on the game thread.
     */
    UFUNCTION(BlueprintCallable, Category = "BetaHub|Events", meta = (AutoCreateRefTerm = "Values"))
    bool RecordEvent(const FString& Name, const TMap<FString, FString>& Values);

    /** RecordEvent, with where in the world it happened; a location that is not a finite number is refused. */
    UFUNCTION(BlueprintCallable, Category = "BetaHub|Events", meta = (AutoCreateRefTerm = "Values"))
    bool RecordEventAt(const FString& Name, FVector Location, const TMap<FString, FString>& Values);

    /** Add a report module of the game's own. It runs while the BetaHub service runs, if enabled. */
    void RegisterModule(UBH_ReportModule* Module);

    /** The report modules of this game instance; null on a dedicated server. */
    UBH_ReportModules* GetModules() const { return Modules; }

    /** The manager whose service runs in this game instance, if any. */
    UFUNCTION(BlueprintPure, Category = "BetaHub")
    UBH_Manager* GetActiveManager() const;

    /** Called by UBH_Manager::StartService and StopService. A second service is refused before it starts. */
    void RegisterService(UBH_Manager* InManager);
    void UnregisterService(UBH_Manager* InManager);

protected:
    /** The manager this subsystem starts when Spawn Background Service On Startup is set. */
    UPROPERTY(BlueprintReadOnly, Transient, Category = "BetaHub")
    TObjectPtr<UBH_Manager> Manager = nullptr;

    UPROPERTY(Transient)
    TObjectPtr<UBH_ReportModules> Modules = nullptr;

private:
    void SetField(const FString& Name, const FBH_CustomFieldValue& Value);
    bool ResolveAskForEmail(bool bProjectSetting) const;

    /** Set by SetAskForEmail; unset until the game chooses. */
    TOptional<bool> AskForEmailChoice;
    /** Set by SetRecordPerformance; unset until the game chooses. */
    TOptional<bool> RecordPerformanceChoice;

    /** Held weakly: a manager a game created keeps the lifetime the game gave it. */
    TWeakObjectPtr<UBH_Manager> ActiveManager;
    TMap<FString, FBH_CustomFieldValue> CustomFields;
    TMap<FString, FBH_CustomFieldProvider> Providers;
};
