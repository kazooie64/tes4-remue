#include "ParityProgressionScenario.h"
#include "ParityGame.h"
#include "ParityState.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"

void RunParityProgressionScenario(AParityPlayer& P, const FString& Phase, const FString& ReportFile)
{
    UParityState* S=P.State(); auto Report=MakeShared<FJsonObject>(); bool Passed=true;
    auto Check=[&](const TCHAR* Name,bool Value) { Report->SetBoolField(Name,Value); Passed=Passed && Value; };
    auto Observations=MakeShared<FJsonObject>();
    auto Observe=[&](const TCHAR* Name,int32 Slot) {
        const FParitySnapshot& Snapshot=S->GetSnapshot();
        auto O=MakeShared<FJsonObject>(); auto Attributes=MakeShared<FJsonObject>(); auto Allocations=MakeShared<FJsonObject>();
        for(const auto& Pair:Snapshot.Attributes) Attributes->SetNumberField(Pair.Key,Pair.Value);
        for(const auto& Pair:Snapshot.LevelUpAllocations) Allocations->SetNumberField(Pair.Key,Pair.Value);
        O->SetNumberField(TEXT("level"),Snapshot.Level); O->SetBoolField(TEXT("pending"),Snapshot.bLevelUpPending);
        O->SetNumberField(TEXT("progression_schema"),Snapshot.ProgressionStateSchemaVersion);
        O->SetNumberField(TEXT("leveling_experience_pool"),Snapshot.LevelingExperiencePool);
        O->SetNumberField(TEXT("legacy_pending_level_awards"),Snapshot.LegacyPendingLevelAwards);
        O->SetObjectField(TEXT("attributes"),Attributes); O->SetNumberField(TEXT("available_points"),S->LevelUpPointsRemaining());
        O->SetObjectField(TEXT("allocated"),Allocations); O->SetNumberField(TEXT("slot"),Slot);
        O->SetBoolField(TEXT("rest_open"),Snapshot.bRestLevelUpOpen); Observations->SetObjectField(Name,O);
    };
    Report->SetStringField(TEXT("phase"),Phase);
    if(Phase==TEXT("progresswrite"))
    {
        Check(TEXT("travel"),P.Travel(TEXT("MuseumInspection")));
        Check(TEXT("fixture"),S->SeedObservedPendingLevelScenario());
        Check(TEXT("pending_independent_of_level"),S->GetSnapshot().Level==1 && S->GetSnapshot().bLevelUpPending);
        Check(TEXT("begin"),S->BeginRestLevelUp());
        Check(TEXT("add"),S->AdjustLevelAttribute(TEXT("Luck"),1));
        Check(TEXT("luck_cap"),!S->AdjustLevelAttribute(TEXT("Luck"),1));
        Check(TEXT("remove"),S->AdjustLevelAttribute(TEXT("Luck"),-1));
        Check(TEXT("remove_below_zero_rejected"),!S->AdjustLevelAttribute(TEXT("Luck"),-1));
        Check(TEXT("add_again"),S->AdjustLevelAttribute(TEXT("Luck"),1));
        S->CancelRestLevelUp();
        Check(TEXT("cancel_preserves_pending"),S->GetSnapshot().bLevelUpPending && S->GetSnapshot().LevelUpAllocations.IsEmpty());
        Check(TEXT("reopen"),S->BeginRestLevelUp()); S->CancelRestLevelUp();
        Observe(TEXT("before_save1"),1); Check(TEXT("saved_slot1"),S->SaveSlot(1));
    }
    else if(Phase==TEXT("progressread"))
    {
        Check(TEXT("loaded_slot1"),S->LoadSlot(1)); Observe(TEXT("after_load1"),1);
        Check(TEXT("pending_reloaded"),S->GetSnapshot().bLevelUpPending && S->GetSnapshot().Level==1);
        Check(TEXT("begin"),S->BeginRestLevelUp());
        Check(TEXT("trial_strength"),S->AdjustLevelAttribute(TEXT("Strength"),1));
        Check(TEXT("trial_intelligence"),S->AdjustLevelAttribute(TEXT("Intelligence"),1));
        Check(TEXT("trial_luck"),S->AdjustLevelAttribute(TEXT("Luck"),1));
        Check(TEXT("three_attribute_limit_independent"),S->LevelUpPointsRemaining()==6 && !S->AdjustLevelAttribute(TEXT("Willpower"),1));
        Check(TEXT("premature_confirm_rejected"),!S->ConfirmRestLevelUp());
        S->CancelRestLevelUp(); Check(TEXT("reopen_after_trial"),S->BeginRestLevelUp());
        for(int32 I=0; I<5; ++I) Check(*FString::Printf(TEXT("strength_%d"),I),S->AdjustLevelAttribute(TEXT("Strength"),1));
        Check(TEXT("strength_cap"),!S->AdjustLevelAttribute(TEXT("Strength"),1));
        for(int32 I=0; I<3; ++I) Check(*FString::Printf(TEXT("intelligence_%d"),I),S->AdjustLevelAttribute(TEXT("Intelligence"),1));
        Check(TEXT("luck"),S->AdjustLevelAttribute(TEXT("Luck"),1));
        Check(TEXT("costs_exhausted"),S->LevelUpPointsRemaining()==0);
        Check(TEXT("fourth_attribute_rejected"),!S->AdjustLevelAttribute(TEXT("Willpower"),1));
        Observe(TEXT("before_confirm"),1); Check(TEXT("confirm"),S->ConfirmRestLevelUp()); Observe(TEXT("after_confirm"),1);
        const auto& A=S->GetSnapshot().Attributes;
        Check(TEXT("exact_result"),S->GetSnapshot().Level==2 && S->GetSnapshot().bLevelUpPending &&
            A.FindRef(TEXT("Strength"))==60 && A.FindRef(TEXT("Intelligence"))==43 && A.FindRef(TEXT("Luck"))==51);
        Check(TEXT("level_one_threshold_consumed_and_next_remains_pending"),
            FMath::IsNearlyEqual(S->GetSnapshot().LevelingExperiencePool,3101.74169921875f,0.001f) &&
            S->GetSnapshot().LevelingExperiencePool>=UParityState::LevelExperienceThresholdForLevel(2));
        Observe(TEXT("before_save2"),2); Check(TEXT("saved_slot2"),S->SaveSlot(2));
    }
    else if(Phase==TEXT("progressverify"))
    {
        Check(TEXT("loaded_slot2"),S->LoadSlot(2)); Observe(TEXT("after_load2"),2); const auto& A=S->GetSnapshot().Attributes;
        Check(TEXT("persisted_result"),S->GetSnapshot().Level==2 && S->GetSnapshot().bLevelUpPending &&
            A.FindRef(TEXT("Strength"))==60 && A.FindRef(TEXT("Intelligence"))==43 && A.FindRef(TEXT("Luck"))==51);
    }
    else Check(TEXT("known_phase"),false);
    Report->SetObjectField(TEXT("observations"),Observations);
    Report->SetBoolField(TEXT("pass"),Passed); Report->SetStringField(TEXT("scope"),TEXT("Observed pending inspection fixture; allocation is source-guided, not a retail before/after match"));
    FString Out; FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Out));
    const bool Saved=FFileHelper::SaveStringToFile(Out,*ReportFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    FPlatformMisc::RequestExitWithStatus(false,Saved && Passed ? 0 : 3);
}
