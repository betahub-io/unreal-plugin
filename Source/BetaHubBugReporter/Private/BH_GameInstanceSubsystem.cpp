// Copyright (c) 2024-2026 Upsoft sp. z o. o.
#include "BH_GameInstanceSubsystem.h"
#include "BH_CustomFieldRules.h"
#include "BH_EventsModule.h"
#include "BH_HardwareModule.h"
#include "BH_Log.h"
#include "BH_Manager.h"
#include "BH_PluginSettings.h"
#include "BH_ReportModules.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

void UBH_GameInstanceSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);

    if (GEngine->GetNetMode(GetWorld()) == ENetMode::NM_DedicatedServer)
    {
        return;
    }

    UE_LOG(LogBetaHub, Log, TEXT("BH_GameInstanceSubsystem initialized."));

    // Before the service: it starts the modules that are on.
    Modules = NewObject<UBH_ReportModules>(this);
    Modules->AddBuiltInModules();

    UBH_PluginSettings* Settings = GetMutableDefault<UBH_PluginSettings>();

    if (Settings->bSpawnBackgroundServiceOnStartup)
    {
        UE_LOG(LogBetaHub, Log, TEXT("Spawning background service automatically. This can be disabled in the plugin settings."))

        Manager = NewObject<UBH_Manager>(this);
        Manager->StartService(GetGameInstance());
    }
}

void UBH_GameInstanceSubsystem::Deinitialize()
{
    if (Manager)
    {
        Manager->StopService();
    }
}

UBH_GameInstanceSubsystem* UBH_GameInstanceSubsystem::Get(const UObject* WorldContextObject)
{
    const UWorld* World = (GEngine && WorldContextObject)
        ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull)
        : nullptr;
    const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
    return GameInstance ? GameInstance->GetSubsystem<UBH_GameInstanceSubsystem>() : nullptr;
}

UBH_ReportFormWidget* UBH_GameInstanceSubsystem::OpenReportForm(bool bTryCaptureMouse)
{
    UBH_Manager* Active = GetActiveManager();
    if (!Active)
    {
        UE_LOG(LogBetaHub, Warning, TEXT("Cannot open the report form: no BetaHub service runs in this game instance. "
                                          "Enable Spawn Background Service On Startup, or call StartService on a manager."));
        return nullptr;
    }
    return Active->SpawnBugReportWidget(bTryCaptureMouse);
}

void UBH_GameInstanceSubsystem::SetField(const FString& Name, const FBH_CustomFieldValue& Value)
{
    CustomFields.Add(Name, Value);
}

void UBH_GameInstanceSubsystem::SetCustomField(const FString& Name, const FString& Value)
{
    SetField(Name, FBH_CustomFieldValue::FromString(Value));
}

void UBH_GameInstanceSubsystem::SetCustomFieldValues(const FString& Name, const TArray<FString>& Values)
{
    SetField(Name, FBH_CustomFieldValue::FromArray(Values));
}

void UBH_GameInstanceSubsystem::RemoveCustomField(const FString& Name)
{
    CustomFields.Remove(Name);
}

void UBH_GameInstanceSubsystem::RegisterCustomFieldProvider(const FString& Name, FBH_CustomFieldProvider Provider)
{
    Providers.Add(Name, MoveTemp(Provider));
}

void UBH_GameInstanceSubsystem::RegisterCustomFieldProviderDynamic(const FString& Name, FBH_CustomFieldProviderDynamic Provider)
{
    // IsBound also checks the function exists, so a misnamed one is refused here, not on send.
    UObject* Owner = Provider.GetUObject();
    if (!Provider.IsBound() || !Owner)
    {
        UE_LOG(LogBetaHub, Warning, TEXT("Custom field provider '%s' is not bound to a function; it is not registered."), *Name);
        return;
    }
    // Weak on the Blueprint object, as a C++ provider bound with CreateUObject: once the object is
    // gone the provider is skipped, and a value set under the same name goes instead.
    RegisterCustomFieldProvider(Name, FBH_CustomFieldProvider::CreateWeakLambda(Owner, [Provider]()
    {
        return FBH_CustomFieldValue::FromString(Provider.Execute());
    }));
}

void UBH_GameInstanceSubsystem::UnregisterCustomFieldProvider(const FString& Name)
{
    Providers.Remove(Name);
}

TMap<FString, FBH_CustomFieldValue> UBH_GameInstanceSubsystem::CollectCustomFields(const FBH_CustomFieldContext& Context) const
{
    TMap<FString, FBH_CustomFieldValue> Fields;
    // As in the Unity plugin: a suggestion carries no custom fields.
    if (Context.Type != EBH_ReportType::Bug)
    {
        return Fields;
    }
    Fields = CustomFields;
    // A copy: a provider may register or unregister providers, itself included, while it runs.
    const TMap<FString, FBH_CustomFieldProvider> Asked = Providers;
    for (const TPair<FString, FBH_CustomFieldProvider>& Provider : Asked)
    {
        if (Provider.Value.IsBound())
        {
            Fields.Add(Provider.Key, Provider.Value.Execute());
        }
    }
    OnBuildCustomFields.Broadcast(Context, Fields);
    BH_CustomFieldRules::Clean(Fields);
    return Fields;
}

TMap<FString, FBH_CustomFieldValue> UBH_GameInstanceSubsystem::CustomFieldsFor(const UObject* WorldContextObject,
                                                                               const FBH_CustomFieldContext& Context)
{
    const UBH_GameInstanceSubsystem* Subsystem = Get(WorldContextObject);
    return Subsystem ? Subsystem->CollectCustomFields(Context) : TMap<FString, FBH_CustomFieldValue>();
}

const TCHAR* UBH_GameInstanceSubsystem::AskForEmailSwitch = TEXT("BetaHubAskForEmail=");

void UBH_GameInstanceSubsystem::SetAskForEmail(bool bAsk)
{
    AskForEmailChoice = bAsk;
}

bool UBH_GameInstanceSubsystem::IsAskingForEmail() const
{
    return ResolveAskForEmail(GetDefault<UBH_PluginSettings>()->bAskForEmail);
}

bool UBH_GameInstanceSubsystem::AsksForEmail(const UObject* WorldContextObject, bool bProjectSetting)
{
    if (const UBH_GameInstanceSubsystem* Subsystem = Get(WorldContextObject))
    {
        return Subsystem->ResolveAskForEmail(bProjectSetting);
    }
    return AskForEmailOnCommandLine(FCommandLine::Get()).Get(bProjectSetting);
}

namespace BH_GameInstanceSubsystemSwitches
{
    /** -<Switch>true|false|1|0, in any case; unset without it, or with another value, which logs a warning. */
    TOptional<bool> BoolOnCommandLine(const TCHAR* CommandLine, const TCHAR* Switch)
    {
        FString Value;
        if (!CommandLine || !FParse::Value(CommandLine, Switch, Value))
        {
            return TOptional<bool>();
        }
        if (Value == TEXT("true") || Value == TEXT("1"))
        {
            return true;
        }
        if (Value == TEXT("false") || Value == TEXT("0"))
        {
            return false;
        }
        UE_LOG(LogBetaHub, Warning, TEXT("-%s%s is neither true nor false and is ignored."), Switch, *Value);
        return TOptional<bool>();
    }
}

TOptional<bool> UBH_GameInstanceSubsystem::AskForEmailOnCommandLine(const TCHAR* CommandLine)
{
    return BH_GameInstanceSubsystemSwitches::BoolOnCommandLine(CommandLine, AskForEmailSwitch);
}

bool UBH_GameInstanceSubsystem::ResolveAskForEmail(bool bProjectSetting) const
{
    if (AskForEmailChoice.IsSet())
    {
        return AskForEmailChoice.GetValue();
    }
    return AskForEmailOnCommandLine(FCommandLine::Get()).Get(bProjectSetting);
}

const TCHAR* UBH_GameInstanceSubsystem::RecordPerformanceSwitch = TEXT("BetaHubRecordPerformance=");

void UBH_GameInstanceSubsystem::SetRecordPerformance(bool bRecord)
{
    RecordPerformanceChoice = bRecord;
    if (UBH_HardwareModule* Hardware = Modules ? Cast<UBH_HardwareModule>(Modules->Find(UBH_HardwareModule::Id)) : nullptr)
    {
        Hardware->ApplyRecordPerformance();
    }
}

bool UBH_GameInstanceSubsystem::IsRecordingPerformance() const
{
    return RecordPerformanceChoice.IsSet() ? RecordPerformanceChoice.GetValue() : IsRecordingPerformanceByDefault();
}

bool UBH_GameInstanceSubsystem::IsRecordingPerformanceByDefault()
{
    return RecordPerformanceOnCommandLine(FCommandLine::Get()).Get(GetDefault<UBH_PluginSettings>()->bRecordPerformance);
}

TOptional<bool> UBH_GameInstanceSubsystem::RecordPerformanceOnCommandLine(const TCHAR* CommandLine)
{
    return BH_GameInstanceSubsystemSwitches::BoolOnCommandLine(CommandLine, RecordPerformanceSwitch);
}

namespace BH_GameInstanceSubsystemEvents
{
    bool Record(const UBH_ReportModules* Modules, const FString& Name, const TMap<FString, FString>& Values, TOptional<FVector> Location)
    {
        // The modules are the game thread's too: refused before they are touched.
        if (!IsInGameThread())
        {
            UE_LOG(LogBetaHub, Error, TEXT("Event '%s' was recorded off the game thread; record events on the game thread. The event is not recorded."), *Name);
            return false;
        }
        UBH_EventsModule* Events = Modules ? Cast<UBH_EventsModule>(Modules->Find(UBH_EventsModule::Id)) : nullptr;
        return Events && Events->RecordGameEvent(Name, Values, Location);
    }
}

bool UBH_GameInstanceSubsystem::RecordEvent(const FString& Name, const TMap<FString, FString>& Values)
{
    return BH_GameInstanceSubsystemEvents::Record(Modules, Name, Values, TOptional<FVector>());
}

bool UBH_GameInstanceSubsystem::RecordEventAt(const FString& Name, FVector Location, const TMap<FString, FString>& Values)
{
    return BH_GameInstanceSubsystemEvents::Record(Modules, Name, Values, Location);
}

void UBH_GameInstanceSubsystem::SetModuleEnabled(FName ModuleId, bool bEnabled)
{
    if (Modules)
    {
        Modules->SetEnabled(ModuleId, bEnabled);
    }
}

bool UBH_GameInstanceSubsystem::IsModuleEnabled(FName ModuleId) const
{
    return Modules && Modules->IsEnabled(ModuleId);
}

void UBH_GameInstanceSubsystem::RegisterModule(UBH_ReportModule* Module)
{
    if (Modules)
    {
        Modules->Add(Module);
    }
}

UBH_Manager* UBH_GameInstanceSubsystem::GetActiveManager() const
{
    UBH_Manager* Active = ActiveManager.Get();
    return Active && Active->IsServiceRunning() ? Active : nullptr;
}

void UBH_GameInstanceSubsystem::RegisterService(UBH_Manager* InManager)
{
    // UBH_Manager::StartService refuses a second service before starting it; this only keeps the first.
    const UBH_Manager* Active = GetActiveManager();
    if (!Active || Active == InManager)
    {
        ActiveManager = InManager;
    }
}

void UBH_GameInstanceSubsystem::UnregisterService(UBH_Manager* InManager)
{
    if (ActiveManager.Get() == InManager)
    {
        ActiveManager.Reset();
    }
}
