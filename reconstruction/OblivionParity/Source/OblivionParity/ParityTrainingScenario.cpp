#include "ParityGame.h"
#include "ParityState.h"
#include "ParityTraining.h"
#include "ParityPlayback.h"
#include "Kismet/GameplayStatics.h"
#include "GameFramework/PlayerController.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformMisc.h"
#include "HAL/FileManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/OverlapResult.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "TimerManager.h"

namespace
{
int32 ArmorerRank(const FParitySnapshot& Snapshot)
{
    const FParitySkill* Skill=Snapshot.Skills.FindByPredicate([](const FParitySkill& S){return S.SkillKey==TEXT("armorer");});
    return Skill?Skill->Rank:-1;
}

TSharedPtr<FJsonObject> SnapshotJson(const FParitySnapshot& Snapshot)
{
    auto Json=MakeShared<FJsonObject>();
    Json->SetNumberField(TEXT("level"),Snapshot.Level);
    Json->SetNumberField(TEXT("armorer_rank"),ArmorerRank(Snapshot));
    Json->SetNumberField(TEXT("gold"),Snapshot.PlayerGold);
    Json->SetNumberField(TEXT("training_schema"),Snapshot.TrainingStateSchemaVersion);
    Json->SetNumberField(TEXT("training_level"),Snapshot.TrainingLevel);
    Json->SetNumberField(TEXT("lessons_used_this_level"),Snapshot.TrainingLessonsUsedThisLevel);
    Json->SetNumberField(TEXT("progression_schema"),Snapshot.ProgressionStateSchemaVersion);
    Json->SetNumberField(TEXT("leveling_experience_pool"),Snapshot.LevelingExperiencePool);
    Json->SetNumberField(TEXT("legacy_pending_level_awards"),Snapshot.LegacyPendingLevelAwards);
    Json->SetBoolField(TEXT("level_up_pending"),Snapshot.bLevelUpPending);
    Json->SetStringField(TEXT("cell"),Snapshot.PlayerCell);
    auto Attributes=MakeShared<FJsonObject>();
    for (const auto& Pair:Snapshot.Attributes) Attributes->SetNumberField(Pair.Key,Pair.Value);
    Json->SetObjectField(TEXT("attributes"),Attributes);
    return Json;
}

template<typename K,typename V> bool SameMap(const TMap<K,V>& A,const TMap<K,V>& B)
{
    if (A.Num()!=B.Num()) return false;
    for (const auto& Pair:A) { const V* Other=B.Find(Pair.Key); if (!Other || *Other!=Pair.Value) return false; }
    return true;
}

bool SameInventory(const TArray<FParityItem>& A,const TArray<FParityItem>& B)
{
    if (A.Num()!=B.Num()) return false;
    for (int32 I=0; I<A.Num(); ++I)
        if (A[I].RefKey!=B[I].RefKey || A[I].BaseKey!=B[I].BaseKey || A[I].OwnerKey!=B[I].OwnerKey || A[I].DisplayName!=B[I].DisplayName) return false;
    return true;
}

bool SameSkills(const TArray<FParitySkill>& A,const TArray<FParitySkill>& B)
{
    if (A.Num()!=B.Num()) return false;
    for (int32 I=0; I<A.Num(); ++I) if (A[I].SkillKey!=B[I].SkillKey || A[I].Rank!=B[I].Rank) return false;
    return true;
}

bool SameNPCs(const TArray<FParityNPC>& A,const TArray<FParityNPC>& B)
{
    if (A.Num()!=B.Num()) return false;
    for (int32 I=0; I<A.Num(); ++I)
        if (A[I].RefKey!=B[I].RefKey || A[I].Cell!=B[I].Cell || !A[I].Transform.Equals(B[I].Transform) || A[I].Health!=B[I].Health || A[I].bDead!=B[I].bDead) return false;
    return true;
}

bool SameFullSnapshot(const FParitySnapshot& A,const FParitySnapshot& B)
{
    return A.PlayerCell==B.PlayerCell && A.PlayerTransform.Equals(B.PlayerTransform) && SameInventory(A.Inventory,B.Inventory) &&
        SameSkills(A.Skills,B.Skills) && A.SkillSchemaVersion==B.SkillSchemaVersion && A.CollectedRefs==B.CollectedRefs &&
        SameNPCs(A.NPCs,B.NPCs) && A.Level==B.Level && A.TrainingStateSchemaVersion==B.TrainingStateSchemaVersion &&
        A.PlayerGold==B.PlayerGold && A.TrainingLevel==B.TrainingLevel && A.TrainingLessonsUsedThisLevel==B.TrainingLessonsUsedThisLevel &&
        A.ProgressionStateSchemaVersion==B.ProgressionStateSchemaVersion && A.LevelingExperiencePool==B.LevelingExperiencePool &&
        A.LegacyPendingLevelAwards==B.LegacyPendingLevelAwards &&
        SameMap(A.Attributes,B.Attributes) && A.bLevelUpPending==B.bLevelUpPending && A.bRestLevelUpOpen==B.bRestLevelUpOpen &&
        SameMap(A.LevelUpAllocations,B.LevelUpAllocations) && A.SE38Stage==B.SE38Stage && A.SE38Done==B.SE38Done &&
        A.SE38Journal==B.SE38Journal && A.bSE38Complete==B.bSE38Complete && SameMap(A.MuseumItems,B.MuseumItems) &&
        A.MuseumContributions==B.MuseumContributions && A.bMuseumTarget==B.bMuseumTarget && A.SE38JournalKeys==B.SE38JournalKeys;
}

bool SameSnapshotExceptTrainingPurchase(const FParitySnapshot& Before,const FParitySnapshot& After)
{
    FParitySnapshot A=Before, B=After;
    A.PlayerGold=B.PlayerGold;
    A.TrainingLessonsUsedThisLevel=B.TrainingLessonsUsedThisLevel;
    A.ProgressionStateSchemaVersion=B.ProgressionStateSchemaVersion;
    A.LevelingExperiencePool=B.LevelingExperiencePool;
    A.LegacyPendingLevelAwards=B.LegacyPendingLevelAwards;
    A.bLevelUpPending=B.bLevelUpPending;
    FParitySkill* AArmorer=A.Skills.FindByPredicate([](const FParitySkill& Skill){return Skill.SkillKey==TEXT("armorer");});
    FParitySkill* BArmorer=B.Skills.FindByPredicate([](const FParitySkill& Skill){return Skill.SkillKey==TEXT("armorer");});
    if (!AArmorer || !BArmorer) return false;
    AArmorer->Rank=BArmorer->Rank;
    return SameFullSnapshot(A,B);
}

bool WriteReport(const TSharedRef<FJsonObject>& Report,const FString& Path)
{
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
    const FString DiagnosticPath=Path+TEXT(".write-diagnostic.txt");
    auto RecordDiagnostic=[&](const FString& Event) {
        const FString Line=FString::Printf(TEXT("utc=%s event=%s path=%s\n"),*FDateTime::UtcNow().ToIso8601(),*Event,*Path);
        FFileHelper::SaveStringToFile(Line,*DiagnosticPath,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
            &IFileManager::Get(),FILEWRITE_Append);
    };
    RecordDiagnostic(TEXT("serialize_begin"));
    FString Json;
    const TSharedRef<TJsonWriter<>> Writer=TJsonWriterFactory<>::Create(&Json);
    if (!FJsonSerializer::Serialize(Report,Writer))
    {
        FString Phase; Report->TryGetStringField(TEXT("phase"),Phase);
        const FString Fallback=FString::Printf(TEXT("{\"schema\":\"case8-report-error-v1\",\"phase\":\"%s\",\"pass\":false,\"error\":\"report JSON serialization failed\"}"),*Phase);
        RecordDiagnostic(TEXT("serialize_failed"));
        const bool bFallbackSaved=FFileHelper::SaveStringToFile(Fallback,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        RecordDiagnostic(bFallbackSaved?TEXT("fallback_saved"):TEXT("fallback_save_failed"));
        return false;
    }
    RecordDiagnostic(FString::Printf(TEXT("serialize_ok_chars=%d"),Json.Len()));
    const bool bSaved=FFileHelper::SaveStringToFile(Json,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    RecordDiagnostic(bSaved?TEXT("json_saved"):TEXT("json_save_failed"));
    return bSaved;
}
}

void RunParityTrainingScenario(AParityPlayer& P,const FString& Phase,const FString& ReportFile)
{
    UParityState* S=P.State();
    auto Report=MakeShared<FJsonObject>();
    auto Checks=MakeShared<FJsonObject>();
    auto Observations=MakeShared<FJsonObject>();
    bool Passed=true;
    auto Check=[&](const TCHAR* Name,bool Value){Checks->SetBoolField(Name,Value);Passed=Passed&&Value;};
    auto Observe=[&](const TCHAR* Name){Observations->SetObjectField(Name,SnapshotJson(S->GetSnapshot()));};
    Report->SetStringField(TEXT("schema"),TEXT("case8-training-candidate-v1"));
    Report->SetStringField(TEXT("phase"),Phase);
    Report->SetStringField(TEXT("source_scope"),TEXT("training-controls only; transaction-state checks use an injected identity fixture; the normal source-placed trainer route is exercised separately by training-world-write/read"));
    Report->SetStringField(TEXT("synthetic_target_fixture_scope"),TEXT("training-controls phase only; test controls are not route acceptance"));
    Report->SetBoolField(TEXT("source_trainer_route_tested_in_this_phase"),false);
    Report->SetStringField(TEXT("public_interaction_test_method"),TEXT("This phase uses an injected fixture target for transaction controls. training-world-write/read exercises the loaded source trainer through menu travel, collision, aim, Talk, Train, save and fresh-process load."));
    Check(TEXT("synthetic_target_injection_confined_to_training_controls"),Phase==TEXT("training-controls"));

    FParityTrainingOffer Offer;
    FString DataError;
    const bool bOfferLoaded=FParityTrainingData::LoadRohssanArmorerOffer(Offer,DataError);
    Check(TEXT("source_offer_loaded"),bOfferLoaded);
    if (!bOfferLoaded) Report->SetStringField(TEXT("source_data_error"),DataError);

    auto Seed=[&](const FParityTrainingFixture& Fixture)->bool {
        if (!bOfferLoaded || !S || !P.Scene) return false;
        S->NewGame();
        FParitySnapshot& State=S->State;
        State.Attributes=Fixture.Attributes;
        FParitySkill* Armorer=State.Skills.FindByPredicate([](const FParitySkill& Skill){return Skill.SkillKey==TEXT("armorer");});
        if (!Armorer) return false;
        Armorer->Rank=Fixture.ArmorerRank;
        State.Level=Fixture.PlayerLevel;
        State.PlayerGold=Fixture.Gold;
        State.TrainingStateSchemaVersion=1;
        State.TrainingLevel=Fixture.PlayerLevel;
        State.TrainingLessonsUsedThisLevel=Fixture.LessonsUsedThisLevel;
        State.ProgressionStateSchemaVersion=1;
        State.LevelingExperiencePool=Fixture.LevelingExperiencePool;
        State.LegacyPendingLevelAwards=0;
        if (!S->RefreshLevelUpPendingFromExperience()) return false;
        S->SetPlayer(P.Scene->CurrentCellKey,FTransform(P.GetControlRotation(),P.GetActorLocation()));
        P.Page=EParityPage::Play;
        return true;
    };
    auto LoadFixture=[&](const TCHAR* Key,FParityTrainingFixture& Fixture)->bool {
        FString Error;
        if (!FParityTrainingData::LoadCase8Fixture(Key,Fixture,Error)) {
            Report->SetStringField(TEXT("fixture_error"),Error);
            return false;
        }
        return true;
    };
    // These synthetic targets are confined to training-controls transaction fixtures.
    auto InstallInjectedControlTarget=[&](const FString& Cell,const FString& Ref,const FString& Base,const FString& Action) {
        if (!P.Scene) return;
        P.ActiveTrainingRefKey.Empty(); P.ActiveTrainingCellKey.Empty(); P.Page=EParityPage::Play;
        P.Scene->CurrentCellKey=Cell;
        P.Scene->Targets.Empty();
        FParityTarget Target;
        Target.RefKey=Ref; Target.BaseKey=Base; Target.DisplayName=TEXT("Rohssan");
        Target.Action=Action; Target.PromptAction=TEXT("Talk"); Target.Radius=45.f;
        Target.Location=P.GetActorLocation()+FVector(80.f,0.f,60.f);
        P.Scene->Targets.Add(Target);
        if (APlayerController* PC=Cast<APlayerController>(P.GetController())) PC->SetControlRotation(FRotator::ZeroRotator);
    };
    auto InstallExpectedIdentityControlTarget=[&]() {
        InstallInjectedControlTarget(TEXT("Atlas:Oblivion.esm:02C170"),Offer.TrainerRefKey,Offer.TrainerFormKey,TEXT("Talk"));
    };
    auto PublicTalkTrain=[&]() {
        if (!P.Use() || P.Page!=EParityPage::Conversation) return false;
        P.Choose(1);
        return P.Page==EParityPage::Training;
    };

    if (Phase==TEXT("training-write"))
    {
        FParityTrainingFixture Baseline,Expected;
        const bool bFixtures=LoadFixture(TEXT("baseline"),Baseline) && LoadFixture(TEXT("after_purchase"),Expected);
        Check(TEXT("source_fixtures_loaded"),bFixtures);
        Check(TEXT("baseline_seeded"),bFixtures && Seed(Baseline));
        Check(TEXT("baseline_attributes_match_typed_stock_save"),bFixtures && SameMap(S->GetSnapshot().Attributes,Baseline.Attributes));
        Observe(TEXT("before"));
        InstallExpectedIdentityControlTarget();
        Check(TEXT("public_talk_then_train_opens_offer"),PublicTalkTrain());
        const FParityTrainingEvaluation Before=S->EvaluateTrainingOffer(Offer);
        Check(TEXT("observed_rank30_quote_enabled"),Before.SkillRank==30 && Before.bOfferVisible && Before.bQuoteKnown && Before.Cost==300 && Before.bEnoughGold && Before.bTrainEnabled);
        const FParitySnapshot BeforePurchase=S->GetSnapshot();
        Check(TEXT("typed_training_confirm_purchased"),P.Confirm());
        const FParitySnapshot& After=S->GetSnapshot();
        Observe(TEXT("after_purchase"));
        Check(TEXT("rank_gold_count_level_match_stock"),After.Level==Expected.PlayerLevel && ArmorerRank(After)==Expected.ArmorerRank &&
            After.PlayerGold==Expected.Gold && After.TrainingLessonsUsedThisLevel==Expected.LessonsUsedThisLevel);
        Check(TEXT("purchase_changes_only_rank_gold_count"),SameSnapshotExceptTrainingPurchase(BeforePurchase,After));
        const FParityTrainingEvaluation Next=S->EvaluateTrainingOffer(Offer);
        Check(TEXT("next_exact_quote_and_strict_gold_disable"),Next.SkillRank==31 && Next.bQuoteKnown && Next.Cost==Expected.NextObservedQuote && !Next.bEnoughGold && !Next.bTrainEnabled);

        P.Cancel();
        Check(TEXT("service_cancel_returns_to_play"),P.Page==EParityPage::Play);
        Check(TEXT("return_to_supported_save_cell"),P.Travel(TEXT("0002C1C1")));
        P.Menu(); P.Choose(1);
        const bool bSavePage=P.Page==EParityPage::Save && P.SelectSlot(1);
        Check(TEXT("ordinary_save_page_opened"),bSavePage);
        Check(TEXT("ordinary_save_confirmed"),bSavePage && P.Confirm());
        Check(TEXT("save_slot_exists"),S->SlotExists(1));
        Observe(TEXT("after_save"));
    }
    else if (Phase==TEXT("training-read"))
    {
        FParityTrainingFixture Expected;
        const bool bFixture=LoadFixture(TEXT("after_fresh_process_reload"),Expected);
        Check(TEXT("source_fixture_loaded"),bFixture);
        P.Menu(); P.Choose(2);
        const bool bSelected=P.Page==EParityPage::Load && P.SelectSlot(1);
        Check(TEXT("ordinary_load_slot_selected"),bSelected);
        const bool bConfirm=P.Confirm() && P.Page==EParityPage::LoadConfirm;
        Check(TEXT("ordinary_load_confirmation_opened"),bConfirm);
        Check(TEXT("ordinary_load_confirmed"),bConfirm && P.Confirm() && P.Page==EParityPage::Play && P.LoadedSlot==1);
        Observe(TEXT("after_fresh_process_load"));
        const FParitySnapshot& Loaded=S->GetSnapshot();
        Check(TEXT("reload_state_matches_stock_case8"),bFixture && Loaded.Level==Expected.PlayerLevel && ArmorerRank(Loaded)==Expected.ArmorerRank &&
            Loaded.PlayerGold==Expected.Gold && Loaded.TrainingLessonsUsedThisLevel==Expected.LessonsUsedThisLevel &&
            SameMap(Loaded.Attributes,Expected.Attributes));
        const FParitySnapshot BeforeRestProbe=Loaded;
        const bool bRestOpened=S->BeginRestLevelUp();
        S->CancelRestLevelUp();
        Check(TEXT("fresh_load_has_eligible_rest_without_reseeding"),bRestOpened && SameFullSnapshot(BeforeRestProbe,S->GetSnapshot()));
        InstallExpectedIdentityControlTarget();
        Check(TEXT("public_talk_then_train_reopens_offer_after_load"),PublicTalkTrain());
        const FParityTrainingEvaluation Quote=S->EvaluateTrainingOffer(Offer);
        Check(TEXT("loaded_offer_shows_rank31_quote"),P.Page==EParityPage::Training && Quote.bQuoteKnown && Quote.Cost==Expected.NextObservedQuote && !Quote.bTrainEnabled);
        auto OfferView=MakeShared<FJsonObject>();
        OfferView->SetBoolField(TEXT("visible"),Quote.bOfferVisible);
        OfferView->SetBoolField(TEXT("quote_known"),Quote.bQuoteKnown);
        OfferView->SetNumberField(TEXT("rank"),Quote.SkillRank);
        OfferView->SetNumberField(TEXT("cost"),Quote.Cost);
        OfferView->SetNumberField(TEXT("gold"),Quote.Gold);
        OfferView->SetStringField(TEXT("disabled_reason"),Quote.Reason);
        Observations->SetObjectField(TEXT("loaded_offer"),OfferView);
    }
    else if (Phase==TEXT("training-controls"))
    {
        FParityTrainingFixture Baseline;
        const bool bFixture=LoadFixture(TEXT("baseline"),Baseline);
        Check(TEXT("source_fixture_loaded"),bFixture && Seed(Baseline));
        auto SetTraining=[&](int32 Rank,int32 Gold,int32 Lessons) {
            FParitySnapshot& State=S->State;
            FParitySkill* Skill=State.Skills.FindByPredicate([](const FParitySkill& X){return X.SkillKey==TEXT("armorer");});
            if (!Skill) return false;
            Skill->Rank=Rank; State.PlayerGold=Gold; State.TrainingLessonsUsedThisLevel=Lessons;
            State.TrainingLevel=State.Level; State.TrainingStateSchemaVersion=1;
            return true;
        };
        FParityTrainingEvaluation Attempt;
        InstallInjectedControlTarget(TEXT("Atlas:Oblivion.esm:02C171"),Offer.TrainerRefKey,Offer.TrainerFormKey,TEXT("Talk"));
        Check(TEXT("public_use_wrong_cell_rejected"),!P.Use() && P.Page==EParityPage::Play);
        InstallInjectedControlTarget(TEXT("Atlas:Oblivion.esm:02C170"),TEXT("Oblivion.esm:01D159"),Offer.TrainerFormKey,TEXT("Talk"));
        Check(TEXT("public_use_wrong_ref_rejected"),!P.Use() && P.Page==EParityPage::Play);
        InstallInjectedControlTarget(TEXT("Atlas:Oblivion.esm:02C170"),Offer.TrainerRefKey,TEXT("Oblivion.esm:01C14D"),TEXT("Talk"));
        Check(TEXT("public_use_wrong_base_rejected"),!P.Use() && P.Page==EParityPage::Play);
        InstallInjectedControlTarget(TEXT("Atlas:Oblivion.esm:02C170"),Offer.TrainerRefKey,Offer.TrainerFormKey,TEXT("Train"));
        const FParitySnapshot WrongActionBefore=S->GetSnapshot();
        const bool bWrongActionUsed=P.Use();
        Check(TEXT("public_use_wrong_action_rejected"),!bWrongActionUsed && P.Page==EParityPage::Play &&
            SameFullSnapshot(WrongActionBefore,S->GetSnapshot()));
        InstallInjectedControlTarget(TEXT("Atlas:Oblivion.esm:02C170"),Offer.TrainerRefKey,Offer.TrainerFormKey,TEXT("Talk"));
        Check(TEXT("public_talk_then_train_exact_fixture_opened"),PublicTalkTrain());
        Check(TEXT("baseline_rank30_enabled"),S->EvaluateTrainingOffer(Offer).bTrainEnabled);

        FParityTrainingOffer InvalidOffer=Offer;
        if (FParityTrainingQuote* Quote=InvalidOffer.ObservedQuotes.FindByPredicate([](const FParityTrainingQuote& Q){return Q.SkillRank==30;})) Quote->Cost=301;
        FString InvalidOfferReason;
        Check(TEXT("modified_quote_data_invalid"),!FParityTrainingData::ValidateRohssanArmorerOffer(InvalidOffer,InvalidOfferReason));
        const FParitySnapshot InvalidOfferBefore=S->GetSnapshot();
        Check(TEXT("modified_quote_purchase_rejected"),!S->PurchaseTrainingOffer(InvalidOffer,Attempt));
        Check(TEXT("modified_quote_no_mutation"),SameFullSnapshot(InvalidOfferBefore,S->GetSnapshot()));
        P.Cancel();

        Check(TEXT("set_equal_gold"),SetTraining(30,300,0));
        const FParityTrainingEvaluation Equal=S->EvaluateTrainingOffer(Offer);
        Check(TEXT("strict_equal_gold_disables"),Equal.bQuoteKnown && Equal.Cost==300 && !Equal.bEnoughGold && !Equal.bTrainEnabled);
        const FParitySnapshot EqualBefore=S->GetSnapshot();
        Check(TEXT("equal_gold_purchase_rejected"),!S->PurchaseTrainingOffer(Offer,Attempt));
        Check(TEXT("equal_gold_no_mutation"),SameFullSnapshot(EqualBefore,S->GetSnapshot()));

        Check(TEXT("set_underfunded"),SetTraining(30,299,0));
        const FParityTrainingEvaluation Under=S->EvaluateTrainingOffer(Offer);
        Check(TEXT("underfunded_rejected"),Under.bQuoteKnown && !Under.bEnoughGold && !Under.bTrainEnabled);
        const FParitySnapshot UnderBefore=S->GetSnapshot();
        Check(TEXT("underfunded_purchase_rejected"),!S->PurchaseTrainingOffer(Offer,Attempt));
        Check(TEXT("underfunded_no_mutation"),SameFullSnapshot(UnderBefore,S->GetSnapshot()));

        Check(TEXT("set_unobserved_rank"),SetTraining(32,1000,0));
        const FParityTrainingEvaluation Unknown=S->EvaluateTrainingOffer(Offer);
        Check(TEXT("unobserved_rank_fails_closed"),!Unknown.bOfferVisible && !Unknown.bQuoteKnown && !Unknown.bTrainEnabled);
        const FParitySnapshot UnknownBefore=S->GetSnapshot();
        Check(TEXT("unobserved_rank_purchase_rejected"),!S->PurchaseTrainingOffer(Offer,Attempt));
        Check(TEXT("unobserved_rank_no_mutation"),SameFullSnapshot(UnknownBefore,S->GetSnapshot()));

        Check(TEXT("reset_cancel_fixture"),SetTraining(30,Baseline.Gold,0));
        InstallExpectedIdentityControlTarget();
        const bool bCancelTalk=PublicTalkTrain();
        const FParitySnapshot BeforeTrainingCancel=S->GetSnapshot();
        P.Cancel();
        Check(TEXT("training_cancel_returns_without_award"),bCancelTalk && P.Page==EParityPage::Play &&
            SameFullSnapshot(BeforeTrainingCancel,S->GetSnapshot()) &&
            S->GetSnapshot().LevelingExperiencePool==Baseline.LevelingExperiencePool);

        Check(TEXT("set_full_limit"),SetTraining(30,1000,5));
        Check(TEXT("five_of_five_disables"),!S->EvaluateTrainingOffer(Offer).bTrainEnabled);
        Check(TEXT("set_skill_cap"),SetTraining(70,1000,0));
        Check(TEXT("skill_cap_disables"),!S->EvaluateTrainingOffer(Offer).bTrainEnabled);
        FParityTrainingOffer ServiceOff=Offer; ServiceOff.bServiceEnabled=false;
        Check(TEXT("service_off_disables"),!S->EvaluateTrainingOffer(ServiceOff).bTrainEnabled);

        Check(TEXT("reset_disabled_fixture"),SetTraining(30,300,0));
        InstallExpectedIdentityControlTarget();
        Check(TEXT("public_talk_then_train_opens_disabled_offer"),PublicTalkTrain());
        const FParitySnapshot DisabledBefore=S->GetSnapshot();
        Check(TEXT("disabled_training_confirm_rejected"),!P.Confirm());
        Check(TEXT("disabled_training_confirm_no_mutation"),SameFullSnapshot(DisabledBefore,S->GetSnapshot()));
        P.Cancel();

        // Training may not mutate player-level progress that stock evidence did not
        // identify. A true pending/open state is preserved exactly as a no-op field.
        Check(TEXT("reset_pending_fixture"),SetTraining(30,303,0));
        S->State.bLevelUpPending=true; S->State.bRestLevelUpOpen=true;
        S->State.ProgressionStateSchemaVersion=0; S->State.LevelingExperiencePool=0.f; S->State.LegacyPendingLevelAwards=0;
        S->State.LevelUpAllocations.Add(TEXT("Strength"),2);
        const FParitySnapshot PendingBefore=S->GetSnapshot();
        InstallExpectedIdentityControlTarget();
        const bool bPendingUse=PublicTalkTrain();
        FParityTrainingEvaluation PendingPurchase;
        const bool bPendingPurchase=bPendingUse && P.Confirm();
        Check(TEXT("purchase_preserves_unmeasured_pending_state"),bPendingPurchase &&
            S->GetSnapshot().bLevelUpPending==PendingBefore.bLevelUpPending &&
            S->GetSnapshot().bRestLevelUpOpen==PendingBefore.bRestLevelUpOpen &&
            SameMap(S->GetSnapshot().LevelUpAllocations,PendingBefore.LevelUpAllocations) &&
            S->GetSnapshot().Level==PendingBefore.Level && S->GetSnapshot().ProgressionStateSchemaVersion==1 &&
            S->GetSnapshot().LegacyPendingLevelAwards==1 && S->GetSnapshot().LevelingExperiencePool==FMath::Pow(30.f,1.5f));
        P.Cancel();

        Check(TEXT("reset_legacy_pending_save_fixture"),SetTraining(30,303,0));
        S->State.ProgressionStateSchemaVersion=0; S->State.LevelingExperiencePool=0.f;
        S->State.LegacyPendingLevelAwards=0; S->State.bLevelUpPending=true;
        S->State.bRestLevelUpOpen=false; S->State.LevelUpAllocations.Empty();
        static const TCHAR* LegacyAttributeNames[]={TEXT("Strength"),TEXT("Intelligence"),TEXT("Willpower"),TEXT("Agility"),TEXT("Speed"),TEXT("Endurance"),TEXT("Personality"),TEXT("Luck")};
        static const int32 LegacyAttributeValues[]={55,40,40,30,30,55,50,50};
        S->State.Attributes.Empty();
        for (int32 I=0;I<UE_ARRAY_COUNT(LegacyAttributeNames);++I) S->State.Attributes.Add(LegacyAttributeNames[I],LegacyAttributeValues[I]);
        UParitySaveGame* PendingOnly=Cast<UParitySaveGame>(UGameplayStatics::CreateSaveGameObject(UParitySaveGame::StaticClass()));
        if (PendingOnly) {
            PendingOnly->Snapshot=S->GetSnapshot();
            PendingOnly->PreviewSchemaVersion=0; PendingOnly->PreviewLevel=0;
            PendingOnly->PreviewLocationKey.Empty(); PendingOnly->PreviewLocationLabel.Empty();
        }
        const bool bPendingOnlyWritten=PendingOnly && UGameplayStatics::SaveGameToSlot(PendingOnly,TEXT("OblivionParitySlot1"),0);
        Check(TEXT("legacy_pending_only_slot_written"),bPendingOnlyWritten);
        Check(TEXT("legacy_pending_only_slot_migrated"),bPendingOnlyWritten && S->LoadSlot(1) &&
            S->GetSnapshot().ProgressionStateSchemaVersion==0 && S->GetSnapshot().bLevelUpPending &&
            S->GetSnapshot().LevelingExperiencePool==0.f);
        InstallExpectedIdentityControlTarget();
        const bool bLegacyTalk=PublicTalkTrain();
        const bool bLegacyTrained=bLegacyTalk && P.Confirm();
        Check(TEXT("legacy_pending_training_preserves_earned_level"),bLegacyTrained && S->GetSnapshot().Level==1 &&
            S->GetSnapshot().bLevelUpPending && S->GetSnapshot().LegacyPendingLevelAwards==1 &&
            S->GetSnapshot().ProgressionStateSchemaVersion==1 &&
            S->GetSnapshot().LevelingExperiencePool==FMath::Pow(30.f,1.5f));
        P.Cancel();
        const float LegacyXPBeforeRest=S->GetSnapshot().LevelingExperiencePool;
        const bool bLegacyRestOpened=S->BeginRestLevelUp();
        const bool bEmptyAwardRejected=!S->ConfirmRestLevelUp();
        const bool bTemporaryAllocation=S->AdjustLevelAttribute(TEXT("Strength"),1);
        S->CancelRestLevelUp();
        auto LegacyCancelDebug=MakeShared<FJsonObject>();
        LegacyCancelDebug->SetBoolField(TEXT("rest_opened"),bLegacyRestOpened);
        LegacyCancelDebug->SetBoolField(TEXT("empty_confirm_rejected"),bEmptyAwardRejected);
        LegacyCancelDebug->SetBoolField(TEXT("temporary_allocation_accepted"),bTemporaryAllocation);
        LegacyCancelDebug->SetNumberField(TEXT("level"),S->GetSnapshot().Level);
        LegacyCancelDebug->SetBoolField(TEXT("pending"),S->GetSnapshot().bLevelUpPending);
        LegacyCancelDebug->SetNumberField(TEXT("legacy_awards"),S->GetSnapshot().LegacyPendingLevelAwards);
        LegacyCancelDebug->SetNumberField(TEXT("xp_before_cancel"),LegacyXPBeforeRest);
        LegacyCancelDebug->SetNumberField(TEXT("xp_after_cancel"),S->GetSnapshot().LevelingExperiencePool);
        LegacyCancelDebug->SetBoolField(TEXT("rest_open_after_cancel"),S->GetSnapshot().bRestLevelUpOpen);
        LegacyCancelDebug->SetNumberField(TEXT("allocations_after_cancel"),S->GetSnapshot().LevelUpAllocations.Num());
        Observations->SetObjectField(TEXT("legacy_pending_cancel_debug"),LegacyCancelDebug);
        Check(TEXT("legacy_pending_reject_and_cancel_preserve_xp"),bLegacyRestOpened && bEmptyAwardRejected &&
            bTemporaryAllocation && S->GetSnapshot().Level==1 && S->GetSnapshot().bLevelUpPending &&
            S->GetSnapshot().LegacyPendingLevelAwards==1 && S->GetSnapshot().LevelingExperiencePool==LegacyXPBeforeRest &&
            S->GetSnapshot().LevelingExperiencePool==FMath::Pow(30.f,1.5f) && !S->GetSnapshot().bRestLevelUpOpen &&
            S->GetSnapshot().LevelUpAllocations.IsEmpty());

        // Gold is a single scalar mirror of saved Gold001 net. Candidate inventory
        // rows have no stack count, so reject a duplicate item representation.
        Check(TEXT("reset_gold_fixture"),SetTraining(30,303,0));
        FParityItem GoldItem; GoldItem.RefKey=TEXT("test:Gold001"); GoldItem.BaseKey=TEXT("Oblivion.esm:00000F"); GoldItem.DisplayName=TEXT("Gold");
        Check(TEXT("gold_cannot_enter_uncounted_inventory"),!S->AddItem(GoldItem));
        Check(TEXT("good_slot_written_before_conflict"),S->SaveSlot(1));
        TArray<uint8> GoodBytes,AfterBytes;
        const FString SlotPath=FPaths::ProjectSavedDir()/TEXT("SaveGames/OblivionParitySlot1.sav");
        const bool bReadGood=FFileHelper::LoadFileToArray(GoodBytes,*SlotPath);
        S->State.Inventory.Add(GoldItem);
        const bool bInvalidOverwriteRejected=!S->SaveSlot(1);
        const bool bReadAfter=FFileHelper::LoadFileToArray(AfterBytes,*SlotPath);
        Check(TEXT("gold_conflict_write_rejected_without_overwrite"),bReadGood && bInvalidOverwriteRejected && bReadAfter && GoodBytes==AfterBytes);
        S->State.Inventory.RemoveAll([](const FParityItem& I){return I.RefKey==TEXT("test:Gold001");});
        S->State.ProgressionStateSchemaVersion=1; S->State.LevelingExperiencePool=0.f; S->State.LegacyPendingLevelAwards=0;
        S->State.bLevelUpPending=false; S->State.bRestLevelUpOpen=false; S->State.LevelUpAllocations.Empty();

        // A genuine prior format-1 candidate save has the same all-default shape for
        // fields added here. Exercise that shape through Unreal's save serializer.
        UParitySaveGame* Legacy=Cast<UParitySaveGame>(UGameplayStatics::CreateSaveGameObject(UParitySaveGame::StaticClass()));
        if (Legacy)
        {
            Legacy->Snapshot=S->GetSnapshot();
            Legacy->Snapshot.TrainingStateSchemaVersion=0;
            Legacy->Snapshot.PlayerGold=0;
            Legacy->Snapshot.TrainingLevel=0;
            Legacy->Snapshot.TrainingLessonsUsedThisLevel=0;
            Legacy->PreviewSchemaVersion=0;
            Legacy->PreviewLevel=0;
            Legacy->PreviewLocationKey.Empty();
            Legacy->PreviewLocationLabel.Empty();
        }
        const bool bLegacyWrote=Legacy && UGameplayStatics::SaveGameToSlot(Legacy,TEXT("OblivionParitySlot1"),0);
        Check(TEXT("legacy_schema_fixture_written"),bLegacyWrote);
        const bool bLegacyLoaded=bLegacyWrote && S->LoadSlot(1);
        Check(TEXT("legacy_save_migrated"),bLegacyLoaded && S->GetSnapshot().TrainingStateSchemaVersion==1 &&
            S->GetSnapshot().TrainingLevel==S->GetSnapshot().Level && S->GetSnapshot().PlayerGold==0 &&
            S->GetSnapshot().TrainingLessonsUsedThisLevel==0);
        FParitySlotPreview LegacyPreview;
        Check(TEXT("legacy_slot_preview_migrated"),bLegacyLoaded && S->ReadSlotPreview(1,LegacyPreview) && LegacyPreview.bDerivedFromLegacySnapshot);

        UParitySaveGame* Partial=Cast<UParitySaveGame>(UGameplayStatics::CreateSaveGameObject(UParitySaveGame::StaticClass()));
        if (Partial)
        {
            Partial->Snapshot=S->GetSnapshot();
            Partial->Snapshot.TrainingStateSchemaVersion=0;
            Partial->Snapshot.PlayerGold=1;
            Partial->Snapshot.TrainingLevel=0;
            Partial->Snapshot.TrainingLessonsUsedThisLevel=0;
            Partial->PreviewSchemaVersion=0;
            Partial->PreviewLevel=0;
            Partial->PreviewLocationKey.Empty();
            Partial->PreviewLocationLabel.Empty();
        }
        const bool bPartialWrote=Partial && UGameplayStatics::SaveGameToSlot(Partial,TEXT("OblivionParitySlot1"),0);
        Check(TEXT("partial_legacy_fixture_written"),bPartialWrote);
        const FParitySnapshot BeforePartialLoad=S->GetSnapshot();
        Check(TEXT("partial_legacy_state_rejected"),bPartialWrote && !S->LoadSlot(1));
        Check(TEXT("partial_legacy_load_no_mutation"),SameFullSnapshot(BeforePartialLoad,S->GetSnapshot()));

        UParitySaveGame* DuplicateGold=Cast<UParitySaveGame>(UGameplayStatics::CreateSaveGameObject(UParitySaveGame::StaticClass()));
        if (DuplicateGold)
        {
            DuplicateGold->Snapshot=S->GetSnapshot();
            DuplicateGold->Snapshot.TrainingStateSchemaVersion=0;
            DuplicateGold->Snapshot.PlayerGold=0;
            DuplicateGold->Snapshot.TrainingLevel=0;
            DuplicateGold->Snapshot.TrainingLessonsUsedThisLevel=0;
            DuplicateGold->Snapshot.Inventory.Add(GoldItem);
            DuplicateGold->PreviewSchemaVersion=0;
        }
        const bool bDuplicateGoldWrote=DuplicateGold && UGameplayStatics::SaveGameToSlot(DuplicateGold,TEXT("OblivionParitySlot1"),0);
        FParitySlotPreview DuplicateGoldPreview;
        const FParitySnapshot BeforeGoldLoad=S->GetSnapshot();
        Check(TEXT("legacy_gold_item_fixture_written"),bDuplicateGoldWrote);
        Check(TEXT("legacy_gold_stack_ambiguous_load_rejected"),bDuplicateGoldWrote && !S->LoadSlot(1));
        Check(TEXT("legacy_gold_stack_preview_rejected"),!S->ReadSlotPreview(1,DuplicateGoldPreview));
        Check(TEXT("legacy_gold_stack_load_no_mutation"),SameFullSnapshot(BeforeGoldLoad,S->GetSnapshot()));

        S->NewGame();
        Check(TEXT("new_game_sets_typed_ragnarock_attributes"),SameMap(S->GetSnapshot().Attributes,Baseline.Attributes) &&
            S->GetSnapshot().ProgressionStateSchemaVersion==1 && S->GetSnapshot().LevelingExperiencePool==0.f &&
            !S->GetSnapshot().bLevelUpPending);
        Check(TEXT("custom_save_fixture_seeded"),Seed(Baseline));
        S->State.Attributes.FindOrAdd(TEXT("Strength"))=56;
        const TMap<FString,int32> CustomAttributes=S->GetSnapshot().Attributes;
        Check(TEXT("customized_attributes_saved"),S->SaveSlot(2));
        S->NewGame();
        Check(TEXT("new_game_resets_to_observed_default"),SameMap(S->GetSnapshot().Attributes,Baseline.Attributes));
        const bool bCustomLoaded=S->LoadSlot(2);
        Check(TEXT("new_game_does_not_overwrite_custom_saved_attributes"),bCustomLoaded &&
            SameMap(S->GetSnapshot().Attributes,CustomAttributes) && S->GetSnapshot().Attributes.FindRef(TEXT("Strength"))==56);
        Observe(TEXT("after_controls"));
    }
    else
    {
        Check(TEXT("known_phase"),false);
        Report->SetStringField(TEXT("error"),TEXT("Unknown training scenario phase"));
    }

    Report->SetObjectField(TEXT("checks"),Checks);
    Report->SetObjectField(TEXT("observations"),Observations);
    Report->SetBoolField(TEXT("pass"),Passed);
    Report->SetNumberField(TEXT("check_count"),Checks->Values.Num());
    Report->SetStringField(TEXT("limits"),TEXT("The candidate contains no Market District cell or placed Rohssan actor, so the injected target is not a normal walk-up route. Rank prices beyond 30/31, upstream availability, XP/pending level handoff, and level-reset parity are unresolved."));
    const bool bWritten=WriteReport(Report,ReportFile);
    FPlatformMisc::RequestExitWithStatus(false,bWritten&&Passed?0:3);
}

namespace
{
struct FTrainingWorldRun
{
    AParityPlayer* Player=nullptr;
    FString Phase,ReportFile,ProgressFile;
    TSharedRef<FJsonObject> Report;
    TSharedRef<FJsonObject> Checks;
    TSharedRef<FJsonObject> Observations;
    FParityTrainingOffer Offer;
    FParityTrainingFixture Baseline,Expected;
    TArray<FParityTarget> LoadedTargets;
    bool bPassed=true;
    FTimerHandle StageTimer,MovementTimer;
    FVector WalkStart=FVector::ZeroVector;
    FVector WalkEnd=FVector::ZeroVector;
    FVector TrainerTarget=FVector::ZeroVector;
    int32 MovementSteps=0,GroundedSteps=0;
    double WalkStartedAt=0.;
    bool bMovementFinished=false;
    bool bWalkKeyHeld=false;

    FTrainingWorldRun(const FString& InPhase,const FString& InReport)
        : Phase(InPhase),ReportFile(InReport),ProgressFile(InReport+TEXT(".progress.txt")),Report(MakeShared<FJsonObject>()),
          Checks(MakeShared<FJsonObject>()),Observations(MakeShared<FJsonObject>())
    {
        Report->SetStringField(TEXT("schema"),TEXT("case8-sourced-market-training-v1"));
        Report->SetStringField(TEXT("phase"),Phase);
        Report->SetStringField(TEXT("candidate_claim"),TEXT("candidate-only sourced remaster room/landscape and exact Rohssan placement; normal menu, portal, aim/use, walk, transaction, save and fresh-process load paths"));
        Report->SetStringField(TEXT("retail_source_boundary"),TEXT("The 30-to-31 Armorer lesson and 303-to-3 gold change are seeded from the typed stock fixture; this runtime does not read or modify retail saves."));
    }
    void Check(const TCHAR* Key,bool Value) { Checks->SetBoolField(Key,Value); bPassed=bPassed&&Value; }
    void ObserveSnapshot(const TCHAR* Key) { if(Player && Player->State()) Observations->SetObjectField(Key,SnapshotJson(Player->State()->GetSnapshot())); }
};

void MarkTrainingProgress(const TSharedRef<FTrainingWorldRun>& R,const TCHAR* Event)
{
    const FString Cell=R->Player && R->Player->Scene?R->Player->Scene->CurrentCellKey:FString();
    const int32 Page=R->Player?int32(R->Player->Page):-1;
    const FVector Position=R->Player?R->Player->GetActorLocation():FVector::ZeroVector;
    const FString Text=FString::Printf(TEXT("utc=%s schema=1 phase=%s event=%s cell=%s page=%d position_ue_cm=%s\n"),
        *FDateTime::UtcNow().ToIso8601(),*R->Phase,Event,*Cell,Page,*Position.ToString());
    FFileHelper::SaveStringToFile(Text,*R->ProgressFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
        &IFileManager::Get(),FILEWRITE_Append);
}

TArray<TSharedPtr<FJsonValue>> TrainingVecJson(const FVector& V)
{
    TArray<TSharedPtr<FJsonValue>> A;
    const double Values[]={V.X,V.Y,V.Z};
    for (double Value : Values)
    {
        if (FMath::IsFinite(Value)) A.Add(MakeShared<FJsonValueNumber>(Value));
        else A.Add(MakeShared<FJsonValueNull>());
    }
    return A;
}

void SetTrainingNumber(const TSharedRef<FJsonObject>& Object,const TCHAR* Key,double Value)
{
    if (FMath::IsFinite(Value)) Object->SetNumberField(Key,Value);
    else Object->SetField(Key,MakeShared<FJsonValueNull>());
}

void FinishTrainingWorldRun(TSharedRef<FTrainingWorldRun> R)
{
    if (!R->Player || !R->Player->GetWorld()) return;
    MarkTrainingProgress(R,TEXT("finish_before_report_write"));
    if (R->bWalkKeyHeld)
    {
        MarkTrainingProgress(R,TEXT("finish_before_normal_w_release"));
        AParityPlayback::DispatchKey(*R->Player,EKeys::W,false);
        R->bWalkKeyHeld=false;
        MarkTrainingProgress(R,TEXT("finish_after_normal_w_release"));
    }
    R->Player->GetWorld()->GetTimerManager().ClearTimer(R->StageTimer);
    MarkTrainingProgress(R,TEXT("finish_after_stage_timer_clear"));
    R->Player->GetWorld()->GetTimerManager().ClearTimer(R->MovementTimer);
    MarkTrainingProgress(R,TEXT("finish_after_movement_timer_clear"));
    R->Report->SetObjectField(TEXT("checks"),R->Checks);
    R->Report->SetObjectField(TEXT("observations"),R->Observations);
    R->Report->SetBoolField(TEXT("pass"),R->bPassed);
    R->Report->SetNumberField(TEXT("check_count"),R->Checks->Values.Num());
    R->Report->SetStringField(TEXT("limits"),TEXT("Sourced room static render meshes are used as candidate collision, not native cooked collision. The Market District exterior includes only one remaster heightmap component and exact door render parts; no buildings/streaming/foliage. The trainer is a visible non-colliding proxy box with exact placed identity, not a reconstructed NPC mesh/AI/schedule. Only the observed rank 30 and 31 quote points are implemented. The public exterior pose is a staged stock saved pose; no full city walk is claimed."));
    const bool bWritten=WriteReport(R->Report,R->ReportFile);
    MarkTrainingProgress(R,bWritten?TEXT("finish_report_written"):TEXT("finish_report_failed"));
    FPlatformMisc::RequestExitWithStatus(false,bWritten&&R->bPassed?0:3);
}

void AdvanceCase8TrainingWorldStage(TSharedRef<FTrainingWorldRun> R,int32 Stage);

void ScheduleTrainingWorldStage(const TSharedRef<FTrainingWorldRun>& R,int32 Stage,float Delay)
{
    AParityPlayer* P=R->Player;
    if (!P || !P->GetWorld()) return;
    P->GetWorld()->GetTimerManager().SetTimer(R->StageTimer,
        FTimerDelegate::CreateWeakLambda(P,[R,Stage](){
            AdvanceCase8TrainingWorldStage(R,Stage);
        }),Delay,false);
}

void AdvanceCase8TrainingWorldStage(TSharedRef<FTrainingWorldRun> R,int32 Stage)
{
    const FString StageEvent=FString::Printf(TEXT("stage_%d_callback_entered"),Stage);
    MarkTrainingProgress(R,*StageEvent);
    AParityPlayer* P=R->Player;
    if (!P || !P->GetWorld() || !P->Scene || !P->State()) { FinishTrainingWorldRun(R); return; }
    UParityState* S=P->State();
    auto FindTarget=[&](const FString& Ref)->const FParityTarget* {
        R->LoadedTargets=P->Scene->GetTargets();
        return R->LoadedTargets.FindByPredicate([&](const FParityTarget& T){return T.RefKey==Ref;});
    };
    if (Stage==1)
    {
        const UCharacterMovementComponent* Movement=P->GetCharacterMovement();
        const bool bGrounded=Movement && Movement->IsMovingOnGround();
        R->Check(TEXT("market_saved_player_pose_grounded_on_source_heightmap"),bGrounded);
        R->Check(TEXT("market_player_position_is_finite"),!P->GetActorLocation().ContainsNaN());
        R->Observations->SetArrayField(TEXT("market_player_after_settle_ue_cm"),TrainingVecJson(P->GetActorLocation()));
        const FParityTarget* Door=FindTarget(TEXT("Oblivion.esm:02C3DB"));
        R->Check(TEXT("exact_source_market_door_target_loaded"),Door && Door->Action==TEXT("Door") && Door->DestinationCell==TEXT("Atlas:Oblivion.esm:02C170"));
        if (!Door) { FinishTrainingWorldRun(R); return; }
        R->Check(TEXT("market_door_target_position_is_finite"),!Door->Location.ContainsNaN());
        const FVector Eye=P->GetActorLocation()+FVector(0,0,60);
        P->RestorePose(FTransform((Door->Location-Eye).Rotation(),P->GetActorLocation()));
        FParityTarget Aimed;
        const bool bAimed=P->Aim(Aimed) && Aimed.RefKey==TEXT("Oblivion.esm:02C3DB");
        R->Check(TEXT("normal_aim_selects_public_market_door"),bAimed);
        MarkTrainingProgress(R,TEXT("before_normal_public_door_use"));
        const bool bUsed=bAimed && P->Use();
        MarkTrainingProgress(R,TEXT("after_normal_public_door_use"));
        const TArray<FParityTarget> DestTargets=P->Scene->GetTargets();
        const bool bDestinationTrainer=DestTargets.ContainsByPredicate([](const FParityTarget& T){
            return T.RefKey==TEXT("Oblivion.esm:01D15A") && T.BaseKey==TEXT("Oblivion.esm:01C14C") && T.Action==TEXT("Talk");
        });
        R->Report->SetBoolField(TEXT("door_use_returned_true"),bUsed);
        R->Report->SetStringField(TEXT("cell_after_door_use_attempt"),P->Scene->CurrentCellKey);
        R->Report->SetBoolField(TEXT("world_last_load_success_after_door_use"),P->Scene->WasLastCellLoadSuccessful());
        R->Report->SetBoolField(TEXT("exact_trainer_target_after_door_use"),bDestinationTrainer);
        R->Check(TEXT("normal_use_enters_a_fighting_chance"),bUsed && P->Scene->CurrentCellKey==TEXT("Atlas:Oblivion.esm:02C170"));
        if (!bUsed) { FinishTrainingWorldRun(R); return; }
        R->Observations->SetStringField(TEXT("cell_after_door_use"),P->Scene->CurrentCellKey);
        R->Observations->SetArrayField(TEXT("shop_entry_player_ue_cm"),TrainingVecJson(P->GetActorLocation()));
        ScheduleTrainingWorldStage(R,2,0.45f);
        return;
    }
    if (Stage==2)
    {
        const FParityTarget* Trainer=FindTarget(TEXT("Oblivion.esm:01D15A"));
        R->Check(TEXT("exact_placed_rohssan_talk_target_loaded"),Trainer && Trainer->BaseKey==TEXT("Oblivion.esm:01C14C") && Trainer->Action==TEXT("Talk"));
        if (!Trainer) { FinishTrainingWorldRun(R); return; }
        R->Check(TEXT("trainer_target_position_is_finite"),!Trainer->Location.ContainsNaN());
        R->TrainerTarget=Trainer->Location;
        R->WalkStart=P->GetActorLocation();
        R->WalkStartedAt=P->GetWorld()->GetTimeSeconds();
        const FVector Delta=Trainer->Location-P->GetActorLocation();
        const FVector Horizontal(Delta.X,Delta.Y,0.f);
        if (Horizontal.IsNearlyZero()) { FinishTrainingWorldRun(R); return; }
        const FRotator WalkRotation=Horizontal.Rotation();
        P->RestorePose(FTransform(WalkRotation,P->GetActorLocation()));
        const FVector WalkDirection=Horizontal.GetSafeNormal();
        const FVector ControlForward=P->GetControlRotation().Vector().GetSafeNormal2D();
        R->Observations->SetArrayField(TEXT("trainer_target_ue_cm"),TrainingVecJson(R->TrainerTarget));
        R->Observations->SetArrayField(TEXT("walk_direction_unit"),TrainingVecJson(WalkDirection));
        R->Observations->SetArrayField(TEXT("walk_actor_forward_unit"),TrainingVecJson(P->GetActorForwardVector()));
        R->Observations->SetArrayField(TEXT("walk_controller_forward_unit"),TrainingVecJson(ControlForward));
        SetTrainingNumber(R->Observations,TEXT("walk_controller_forward_dot_target"),FVector::DotProduct(ControlForward,WalkDirection));
        R->Observations->SetBoolField(TEXT("walk_input_ignored_before_start"),P->IsMoveInputIgnored());
        R->Observations->SetBoolField(TEXT("walk_controller_present"),P->GetController()!=nullptr);
        R->Observations->SetStringField(TEXT("walk_controller_class"),P->GetController()?P->GetController()->GetClass()->GetPathName():FString());
        R->Observations->SetBoolField(TEXT("walk_movement_component_active"),P->GetCharacterMovement()->IsActive());
        R->Observations->SetBoolField(TEXT("walk_movement_component_tick_enabled"),P->GetCharacterMovement()->IsComponentTickEnabled());

        // Diagnose the exact source door arrival before movement: an initial capsule
        // overlap and the forward swept capsule are source-scene collision queries.
        TSharedRef<FJsonObject> CollisionStart=MakeShared<FJsonObject>();
        const UCapsuleComponent* Capsule=P->GetCapsuleComponent();
        CollisionStart->SetNumberField(TEXT("capsule_radius_cm"),Capsule?Capsule->GetScaledCapsuleRadius():0.);
        CollisionStart->SetNumberField(TEXT("capsule_half_height_cm"),Capsule?Capsule->GetScaledCapsuleHalfHeight():0.);
        const FCollisionShape CapsuleShape=Capsule?
            FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(),Capsule->GetScaledCapsuleHalfHeight()):
            FCollisionShape::MakeCapsule(30.f,90.f);
        FCollisionQueryParams CapsuleQuery(SCENE_QUERY_STAT(Case8TrainerApproach),false,P);
        TArray<FOverlapResult> InitialOverlaps;
        const bool bHasOverlaps=P->GetWorld()->OverlapMultiByChannel(InitialOverlaps,P->GetActorLocation(),P->GetActorQuat(),ECC_Pawn,CapsuleShape,CapsuleQuery);
        TArray<TSharedPtr<FJsonValue>> OverlapRows;
        if (bHasOverlaps) for (const FOverlapResult& Overlap:InitialOverlaps)
        {
            const UPrimitiveComponent* Component=Overlap.GetComponent();
            auto Row=MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("actor"),Overlap.GetActor()?Overlap.GetActor()->GetName():FString());
            Row->SetStringField(TEXT("component"),Component?Component->GetName():FString());
            TArray<TSharedPtr<FJsonValue>> Tags;
            if (Component) for (const FName& Tag:Component->ComponentTags) Tags.Add(MakeShared<FJsonValueString>(Tag.ToString()));
            Row->SetArrayField(TEXT("component_tags"),Tags);
            OverlapRows.Add(MakeShared<FJsonValueObject>(Row));
        }
        CollisionStart->SetArrayField(TEXT("initial_capsule_overlaps"),OverlapRows);
        FHitResult ForwardSweep;
        const bool bForwardBlocking=P->GetWorld()->SweepSingleByChannel(ForwardSweep,P->GetActorLocation(),
            P->GetActorLocation()+WalkDirection*1000.f,P->GetActorQuat(),ECC_Pawn,CapsuleShape,CapsuleQuery);
        CollisionStart->SetBoolField(TEXT("forward_capsule_sweep_blocked"),bForwardBlocking && ForwardSweep.bBlockingHit);
        CollisionStart->SetNumberField(TEXT("forward_sweep_distance_cm"),bForwardBlocking?ForwardSweep.Distance:1000.);
        CollisionStart->SetArrayField(TEXT("forward_sweep_hit_normal"),TrainingVecJson(bForwardBlocking?ForwardSweep.ImpactNormal:FVector::ZeroVector));
        const UPrimitiveComponent* ForwardComponent=ForwardSweep.GetComponent();
        CollisionStart->SetStringField(TEXT("forward_sweep_component"),ForwardComponent?ForwardComponent->GetName():FString());
        TArray<TSharedPtr<FJsonValue>> ForwardTags;
        if (ForwardComponent) for (const FName& Tag:ForwardComponent->ComponentTags) ForwardTags.Add(MakeShared<FJsonValueString>(Tag.ToString()));
        CollisionStart->SetArrayField(TEXT("forward_sweep_component_tags"),ForwardTags);
        R->Observations->SetObjectField(TEXT("door_arrival_collision_diagnostic"),CollisionStart);
        R->MovementSteps=0; R->GroundedSteps=0; R->bMovementFinished=false;
        MarkTrainingProgress(R,TEXT("before_normal_w_key_down"));
        R->bWalkKeyHeld=AParityPlayback::DispatchKey(*P,EKeys::W,true);
        R->Check(TEXT("normal_player_controller_w_key_down_dispatched"),R->bWalkKeyHeld);
        R->Observations->SetBoolField(TEXT("normal_player_controller_w_key_down_dispatched"),R->bWalkKeyHeld);
        MarkTrainingProgress(R,R->bWalkKeyHeld?TEXT("after_normal_w_key_down"):TEXT("normal_w_key_down_unavailable"));
        if (!R->bWalkKeyHeld) { FinishTrainingWorldRun(R); return; }
        MarkTrainingProgress(R,TEXT("before_normal_character_movement"));
        P->GetWorld()->GetTimerManager().SetTimer(R->MovementTimer,
            FTimerDelegate::CreateWeakLambda(P,[R](){
                // Retain a stack-owned strong reference before a stop callback clears
                // its own timer and destroys the delegate closure that captured R.
                TSharedRef<FTrainingWorldRun> Run=R;
                AParityPlayer* Player=Run->Player;
                if (!Player || !Player->GetWorld()) return;
                const FVector Here=Player->GetActorLocation();
                const FVector ToTarget=Run->TrainerTarget-Here;
                if (Player->GetCharacterMovement()->IsMovingOnGround()) ++Run->GroundedSteps;
                ++Run->MovementSteps;
                if (Run->MovementSteps==1 || Run->MovementSteps%60==0)
                {
                    const FString SampleKey=FString::Printf(TEXT("walk_sample_%d"),Run->MovementSteps);
                    Run->Observations->SetArrayField(SampleKey+TEXT("_ue_cm"),TrainingVecJson(Here));
                    Run->Observations->SetArrayField(SampleKey+TEXT("_velocity_cm_s"),TrainingVecJson(Player->GetCharacterMovement()->Velocity));
                    Run->Observations->SetArrayField(SampleKey+TEXT("_last_input_vector"),TrainingVecJson(Player->GetLastMovementInputVector()));
                    Run->Observations->SetArrayField(SampleKey+TEXT("_actor_forward"),TrainingVecJson(Player->GetActorForwardVector()));
                }
                if (ToTarget.Size2D()<=145.f || Run->MovementSteps>=600 || Player->GetWorld()->GetTimeSeconds()-Run->WalkStartedAt>=10.) {
                    MarkTrainingProgress(Run,TEXT("before_movement_timer_clear"));
                    MarkTrainingProgress(Run,TEXT("before_normal_w_key_up"));
                    const bool bReleased=AParityPlayback::DispatchKey(*Player,EKeys::W,false);
                    Run->bWalkKeyHeld=!bReleased;
                    Run->Check(TEXT("normal_player_controller_w_key_up_dispatched"),bReleased);
                    Run->Observations->SetBoolField(TEXT("normal_player_controller_w_key_up_dispatched"),bReleased);
                    MarkTrainingProgress(Run,bReleased?TEXT("after_normal_w_key_up"):TEXT("normal_w_key_up_unavailable"));
                    Player->GetWorld()->GetTimerManager().ClearTimer(Run->MovementTimer);
                    if (!bReleased) { FinishTrainingWorldRun(Run); return; }
                    MarkTrainingProgress(Run,TEXT("after_movement_timer_clear"));
                    Run->WalkEnd=Player->GetActorLocation(); Run->bMovementFinished=true;
                    MarkTrainingProgress(Run,TEXT("normal_character_movement_stop_condition"));
                    SetTrainingNumber(Run->Observations,TEXT("walk_simulated_seconds"),Player->GetWorld()->GetTimeSeconds()-Run->WalkStartedAt);
                    SetTrainingNumber(Run->Observations,TEXT("walk_observation_samples_during_held_input"),Run->MovementSteps);
                    SetTrainingNumber(Run->Observations,TEXT("walk_grounded_samples"),Run->GroundedSteps);
                    Run->Observations->SetArrayField(TEXT("walk_start_ue_cm"),TrainingVecJson(Run->WalkStart));
                    Run->Observations->SetArrayField(TEXT("walk_end_ue_cm"),TrainingVecJson(Run->WalkEnd));
                    SetTrainingNumber(Run->Observations,TEXT("walk_start_to_trainer_cm"),FVector::Dist2D(Run->WalkStart,Run->TrainerTarget));
                    SetTrainingNumber(Run->Observations,TEXT("walk_end_to_trainer_cm"),FVector::Dist(Run->WalkEnd,Run->TrainerTarget));
                    ScheduleTrainingWorldStage(Run,3,0.35f);
                    return;
                }
                if (Run->MovementSteps==1 || Run->MovementSteps%60==0)
                {
                    auto InputProbe=MakeShared<FJsonObject>();
                    InputProbe->SetBoolField(TEXT("move_input_ignored"),Player->IsMoveInputIgnored());
                    InputProbe->SetArrayField(TEXT("last_input_before"),TrainingVecJson(Player->GetLastMovementInputVector()));
                    Run->Observations->SetObjectField(FString::Printf(TEXT("walk_input_probe_%d"),Run->MovementSteps),InputProbe);
                }
            }),0.016f,true);
        return;
    }
    if (Stage==3)
    {
        const UCharacterMovementComponent* Movement=P->GetCharacterMovement();
        const bool bGrounded=Movement && Movement->IsMovingOnGround();
        R->Check(TEXT("trainer_approach_positions_are_finite"),!R->WalkStart.ContainsNaN() && !P->GetActorLocation().ContainsNaN() && !R->TrainerTarget.ContainsNaN());
        const double StartDistance=FVector::Dist2D(R->WalkStart,R->TrainerTarget);
        const double EndDistance=FVector::Dist2D(P->GetActorLocation(),R->TrainerTarget);
        R->Check(TEXT("normal_character_movement_reaches_trainer"),R->bMovementFinished && StartDistance>250. && EndDistance<250. && StartDistance-EndDistance>250.);
        R->Check(TEXT("trainer_approach_settled_on_source_room_collision"),bGrounded);
        const FParityTarget* Trainer=FindTarget(TEXT("Oblivion.esm:01D15A"));
        const FVector Eye=P->GetActorLocation()+FVector(0,0,60);
        if (!Trainer) { FinishTrainingWorldRun(R); return; }
        P->RestorePose(FTransform((Trainer->Location-Eye).Rotation(),P->GetActorLocation()));
        FParityTarget Aimed;
        const bool bAimed=P->Aim(Aimed) && Aimed.RefKey==TEXT("Oblivion.esm:01D15A") && Aimed.Action==TEXT("Talk");
        R->Check(TEXT("normal_aim_selects_placed_rohssan"),bAimed);
        MarkTrainingProgress(R,TEXT("before_normal_rohssan_talk_use"));
        const bool bTalk=bAimed && P->Use() && P->Page==EParityPage::Conversation;
        MarkTrainingProgress(R,TEXT("after_normal_rohssan_talk_use"));
        R->Check(TEXT("normal_use_opens_talk_conversation"),bTalk);
        if (bTalk) P->Choose(1);
        R->Check(TEXT("conversation_train_choice_opens_training"),bTalk && P->Page==EParityPage::Training);
        const FParityTrainingEvaluation Before=S->EvaluateTrainingOffer(R->Offer);
        R->Check(TEXT("stock_fixture_30_quote300_enabled"),Before.SkillRank==30 && Before.Cost==300 && Before.Gold==303 && Before.LessonsUsed==0 && Before.bTrainEnabled);
        const FParitySnapshot BeforePurchase=S->GetSnapshot();
        MarkTrainingProgress(R,TEXT("before_normal_training_confirm"));
        const bool bPurchased=P->Page==EParityPage::Training && P->Confirm();
        MarkTrainingProgress(R,TEXT("after_normal_training_confirm"));
        const FParityTrainingEvaluation After=S->EvaluateTrainingOffer(R->Offer);
        R->Check(TEXT("normal_training_confirm_matches_observed_31_3_1"),bPurchased && ArmorerRank(S->GetSnapshot())==31 && S->GetSnapshot().PlayerGold==3 && S->GetSnapshot().TrainingLessonsUsedThisLevel==1 && S->GetSnapshot().Level==1);
        R->Check(TEXT("training_awards_source_backed_xp_and_derives_pending"),bPurchased &&
            S->GetSnapshot().ProgressionStateSchemaVersion==1 && S->GetSnapshot().LevelingExperiencePool==R->Expected.LevelingExperiencePool &&
            S->GetSnapshot().bLevelUpPending && S->GetSnapshot().LegacyPendingLevelAwards==0 &&
            R->Baseline.LevelingExperiencePool+FMath::Pow(30.f,1.5f)==R->Expected.LevelingExperiencePool);
        R->Check(TEXT("purchase_mutates_only_observed_training_fields"),bPurchased && SameSnapshotExceptTrainingPurchase(BeforePurchase,S->GetSnapshot()));
        R->Check(TEXT("next_rank_quote310_disabled_at_3_gold"),After.SkillRank==31 && After.Cost==310 && After.Gold==3 && !After.bTrainEnabled);
        R->ObserveSnapshot(TEXT("after_purchase"));
        P->Cancel();
        bool bSaveMenu=false;
        bSaveMenu=(P->Page==EParityPage::Play);
        if (bSaveMenu) { P->Menu(); P->Choose(1); }
        bool bSavePage=false;
        if (P->Page==EParityPage::Save) bSavePage=P->SelectSlot(1);
        R->Check(TEXT("ordinary_save_menu_and_slot_opened"),bSavePage);
        bool bSaved=bSavePage;
        MarkTrainingProgress(R,TEXT("before_ordinary_save_confirm"));
        if (bSaved) bSaved=P->Confirm();
        if (bSaved && P->State()) bSaved=P->State()->SlotExists(1);
        MarkTrainingProgress(R,TEXT("after_ordinary_save_confirm"));
        R->Check(TEXT("ordinary_save_persists_shop_cell_and_purchase"),bSaved && S->GetSnapshot().PlayerCell==TEXT("Atlas:Oblivion.esm:02C170") && ArmorerRank(S->GetSnapshot())==31 && S->GetSnapshot().PlayerGold==3 && S->GetSnapshot().LevelingExperiencePool==R->Expected.LevelingExperiencePool && S->GetSnapshot().bLevelUpPending);
        FParitySlotPreview Preview;
        const bool bPreview=bSaved && S->ReadSlotPreview(1,Preview);
        R->Check(TEXT("saved_preview_names_shop_cell_and_level"),bPreview && Preview.Level==1 && Preview.LocationKey==TEXT("Atlas:Oblivion.esm:02C170") && Preview.LocationLabel==TEXT("A Fighting Chance"));
        R->Observations->SetStringField(TEXT("saved_location_label"),bPreview?Preview.LocationLabel:FString());
        R->Observations->SetStringField(TEXT("saved_location_key"),bPreview?Preview.LocationKey:FString());
        R->ObserveSnapshot(TEXT("after_save"));
        FinishTrainingWorldRun(R);
        return;
    }
    if (Stage==4)
    {
        const UCharacterMovementComponent* Movement=P->GetCharacterMovement();
        R->Check(TEXT("fresh_load_reconstructs_exact_shop_cell"),P->Scene->CurrentCellKey==TEXT("Atlas:Oblivion.esm:02C170") && P->LoadedSlot==1);
        R->Check(TEXT("fresh_load_restores_observed_training_state"),S->GetSnapshot().PlayerGold==R->Expected.Gold && ArmorerRank(S->GetSnapshot())==R->Expected.ArmorerRank && S->GetSnapshot().TrainingLessonsUsedThisLevel==R->Expected.LessonsUsedThisLevel && S->GetSnapshot().Level==R->Expected.PlayerLevel && S->GetSnapshot().LevelingExperiencePool==R->Expected.LevelingExperiencePool && S->GetSnapshot().bLevelUpPending && SameMap(S->GetSnapshot().Attributes,R->Expected.Attributes));
        const FParitySnapshot BeforeRestProbe=S->GetSnapshot();
        const bool bRestOpened=S->BeginRestLevelUp();
        S->CancelRestLevelUp();
        R->Check(TEXT("fresh_load_has_eligible_rest_without_reseeding"),bRestOpened && SameFullSnapshot(BeforeRestProbe,S->GetSnapshot()));
        R->Check(TEXT("fresh_load_rebuilds_rohssan_target"),FindTarget(TEXT("Oblivion.esm:01D15A"))!=nullptr);
        R->Check(TEXT("fresh_load_restores_room_support"),Movement && Movement->IsMovingOnGround());
        R->ObserveSnapshot(TEXT("after_fresh_process_menu_load"));
        const FParityTarget* Trainer=FindTarget(TEXT("Oblivion.esm:01D15A"));
        if (!Trainer) { FinishTrainingWorldRun(R); return; }
        const FVector Eye=P->GetActorLocation()+FVector(0,0,60);
        P->RestorePose(FTransform((Trainer->Location-Eye).Rotation(),P->GetActorLocation()));
        FParityTarget Aimed;
        const bool bAimed=P->Aim(Aimed) && Aimed.RefKey==TEXT("Oblivion.esm:01D15A") && Aimed.Action==TEXT("Talk");
        R->Check(TEXT("fresh_load_normal_aim_selects_rohssan"),bAimed);
        const bool bTalk=bAimed && P->Use() && P->Page==EParityPage::Conversation;
        R->Check(TEXT("fresh_load_normal_talk_opens_conversation"),bTalk);
        if (bTalk) P->Choose(1);
        const FParityTrainingEvaluation Next=S->EvaluateTrainingOffer(R->Offer);
        R->Check(TEXT("fresh_load_reopens_only_observed_310_quote"),P->Page==EParityPage::Training && Next.SkillRank==31 && Next.Cost==310 && !Next.bTrainEnabled);
        R->ObserveSnapshot(TEXT("final_after_reload_interaction"));
        FinishTrainingWorldRun(R);
        return;
    }
}
}

void RunParityTrainingWorldScenario(AParityPlayer& P,const FString& Phase,const FString& ReportFile)
{
    auto R=MakeShared<FTrainingWorldRun>(Phase,ReportFile);
    R->Player=&P;
    MarkTrainingProgress(R,TEXT("scenario_entered"));
    UParityState* S=P.State();
    FString Error;
    const bool bOffer=FParityTrainingData::LoadRohssanArmorerOffer(R->Offer,Error);
    const TCHAR* ExpectedKey=Phase==TEXT("training-world-write")?TEXT("baseline"):TEXT("after_fresh_process_reload");
    const bool bFixture=FParityTrainingData::LoadCase8Fixture(TEXT("baseline"),R->Baseline,Error) &&
        FParityTrainingData::LoadCase8Fixture(TEXT("after_fresh_process_reload"),R->Expected,Error);
    R->Check(TEXT("source_offer_and_fixtures_loaded"),bOffer && bFixture);
    R->Report->SetStringField(TEXT("fixture_key_used"),ExpectedKey);
    const FParityTrainingFixture& StockFixture=Phase==TEXT("training-world-write")?R->Baseline:R->Expected;
    R->Report->SetStringField(TEXT("stock_fixture_save"),StockFixture.SourceSave);
    R->Report->SetStringField(TEXT("stock_fixture_save_sha256"),StockFixture.SourceSaveSha256);
    if (!bOffer || !bFixture || !S || !P.Scene) {
        R->Report->SetStringField(TEXT("error"),Error);
        FinishTrainingWorldRun(R);
        return;
    }
    if (Phase==TEXT("training-world-write")) {
        S->NewGame();
        FParitySnapshot& State=S->State;
        State.Attributes=R->Baseline.Attributes;
        R->Check(TEXT("baseline_attributes_match_typed_stock_save"),SameMap(State.Attributes,R->Baseline.Attributes));
        FParitySkill* Armorer=State.Skills.FindByPredicate([](const FParitySkill& X){return X.SkillKey==TEXT("armorer");});
        if (!Armorer) { R->Check(TEXT("armorer_skill_present"),false); FinishTrainingWorldRun(R); return; }
        Armorer->Rank=R->Baseline.ArmorerRank;
        State.Level=R->Baseline.PlayerLevel; State.PlayerGold=R->Baseline.Gold;
        State.TrainingStateSchemaVersion=1; State.TrainingLevel=R->Baseline.PlayerLevel;
        State.TrainingLessonsUsedThisLevel=R->Baseline.LessonsUsedThisLevel;
        State.ProgressionStateSchemaVersion=1; State.LevelingExperiencePool=R->Baseline.LevelingExperiencePool;
        State.LegacyPendingLevelAwards=0;
        if (!S->RefreshLevelUpPendingFromExperience()) { R->Check(TEXT("seed_progression_state_valid"),false); FinishTrainingWorldRun(R); return; }
        S->SetPlayer(P.Scene->CurrentCellKey,FTransform(P.GetControlRotation(),P.GetActorLocation()));
        P.Page=EParityPage::Play;
        MarkTrainingProgress(R,TEXT("before_normal_menu_atlas_travel"));
        P.Menu(); P.Choose(4); P.Choose(6);
        const bool bAtlas=P.Page==EParityPage::Atlas && P.AtlasCells.IsValidIndex(P.AtlasIndex) && P.AtlasCells[P.AtlasIndex]==TEXT("Oblivion.esm:01BD20");
        R->Check(TEXT("normal_menu_opens_market_atlas_destination"),bAtlas);
        MarkTrainingProgress(R,TEXT("after_normal_menu_atlas_travel"));
        MarkTrainingProgress(R,TEXT("before_normal_atlas_confirm"));
        const bool bTravel=bAtlas && P.Confirm() && P.Scene->CurrentCellKey==TEXT("Atlas:Oblivion.esm:01BD20");
        MarkTrainingProgress(R,TEXT("after_normal_atlas_confirm"));
        R->Check(TEXT("normal_atlas_travel_loads_geographic_market_cell"),bTravel);
        if (!bTravel) { FinishTrainingWorldRun(R); return; }
        // The origin is the exact saved stock player location; staging local zero places
        // the candidate capsule at that typed stock exterior pose for this collision probe.
        P.RestorePose(FTransform(FRotator(0,135,0),FVector::ZeroVector));
        R->Report->SetStringField(TEXT("staged_stock_pose_source"),TEXT("Sol8PublicDoor29 typed PlayerRef; exact cell origin is the converted saved UE position; yaw is TES saved yaw converted by the existing Atlas contract"));
        R->Observations->SetArrayField(TEXT("staged_market_player_local_ue_cm"),TrainingVecJson(P.GetActorLocation()));
        R->ObserveSnapshot(TEXT("seeded_before_world_route"));
        ScheduleTrainingWorldStage(R,1,0.55f);
        return;
    }
    if (Phase==TEXT("training-world-read")) {
        P.Page=EParityPage::Play;
        P.Menu(); P.Choose(2);
        const bool bLoadPage=P.Page==EParityPage::Load && P.SelectSlot(1);
        MarkTrainingProgress(R,TEXT("before_normal_load_confirm_sequence"));
        const bool bConfirmPage=bLoadPage && P.Confirm() && P.Page==EParityPage::LoadConfirm;
        const bool bLoaded=bConfirmPage && P.Confirm() && P.Page==EParityPage::Play && P.LoadedSlot==1;
        MarkTrainingProgress(R,TEXT("after_normal_load_confirm_sequence"));
        R->Check(TEXT("normal_menu_load_confirms_slot1"),bLoaded);
        if (!bLoaded) { FinishTrainingWorldRun(R); return; }
        ScheduleTrainingWorldStage(R,4,0.55f);
        return;
    }
    R->Check(TEXT("known_world_phase"),false);
    FinishTrainingWorldRun(R);
}
