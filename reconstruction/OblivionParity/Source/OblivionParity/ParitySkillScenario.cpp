#include "ParitySkillScenario.h"
#include "ParityGame.h"
#include "ParityState.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Misc/EngineVersion.h"
#include "HAL/PlatformMisc.h"
#include "Serialization/JsonSerializer.h"

namespace
{
using JObject=TSharedRef<FJsonObject>;
using JValues=TArray<TSharedPtr<FJsonValue>>;

const int32 HeldOutDungeonRanks[]={5,5,10,5,10,10,15,5,5,5,5,5,5,5,5,5,5,15,5,5,15};

TArray<FParitySkill> HeldOutObservedDungeonSkills()
{
    TArray<FParitySkill> Skills=UParityState::ObservedNewGameSkillRanks();
    if(Skills.Num()!=UE_ARRAY_COUNT(HeldOutDungeonRanks)) return {};
    for(int32 I=0; I<Skills.Num(); ++I) Skills[I].Rank=HeldOutDungeonRanks[I];
    return Skills;
}

JValues SkillsJson(const TArray<FParitySkill>& Skills)
{
    JValues Values;
    for(const FParitySkill& Skill:Skills) {
        auto Value=MakeShared<FJsonObject>();
        Value->SetStringField(TEXT("key"),Skill.SkillKey);
        Value->SetStringField(TEXT("name"),UParityState::SkillDisplayName(Skill.SkillKey));
        Value->SetNumberField(TEXT("rank"),Skill.Rank);
        Values.Add(MakeShared<FJsonValueObject>(Value));
    }
    return Values;
}

JValues InventoryJson(const TArray<FParityItem>& Inventory)
{
    JValues Values;
    for(const FParityItem& Item:Inventory) {
        auto Value=MakeShared<FJsonObject>();
        Value->SetStringField(TEXT("ref"),Item.RefKey);
        Value->SetStringField(TEXT("base"),Item.BaseKey);
        Value->SetStringField(TEXT("owner"),Item.OwnerKey);
        Value->SetStringField(TEXT("display"),Item.DisplayName);
        Values.Add(MakeShared<FJsonValueObject>(Value));
    }
    return Values;
}

bool SameSkills(const TArray<FParitySkill>& A,const TArray<FParitySkill>& B)
{
    if(A.Num()!=B.Num()) return false;
    for(int32 I=0; I<A.Num(); ++I)
        if(A[I].SkillKey!=B[I].SkillKey || A[I].Rank!=B[I].Rank) return false;
    return true;
}

bool SameInventory(const TArray<FParityItem>& A,const TArray<FParityItem>& B)
{
    if(A.Num()!=B.Num()) return false;
    for(int32 I=0; I<A.Num(); ++I)
        if(A[I].RefKey!=B[I].RefKey || A[I].BaseKey!=B[I].BaseKey ||
           A[I].OwnerKey!=B[I].OwnerKey || A[I].DisplayName!=B[I].DisplayName) return false;
    return true;
}

bool SameNPCs(const TArray<FParityNPC>& A,const TArray<FParityNPC>& B)
{
    if(A.Num()!=B.Num()) return false;
    for(int32 I=0; I<A.Num(); ++I)
        if(A[I].RefKey!=B[I].RefKey || A[I].Cell!=B[I].Cell ||
           !A[I].Transform.Equals(B[I].Transform) || A[I].Health!=B[I].Health || A[I].bDead!=B[I].bDead) return false;
    return true;
}

template<typename K,typename V>
bool SameMap(const TMap<K,V>& A,const TMap<K,V>& B)
{
    if(A.Num()!=B.Num()) return false;
    for(const auto& Pair:A) {
        const V* Other=B.Find(Pair.Key);
        if(!Other || *Other!=Pair.Value) return false;
    }
    return true;
}

bool SameNonSkillSnapshot(const FParitySnapshot& A,const FParitySnapshot& B)
{
    return A.PlayerCell==B.PlayerCell && A.PlayerTransform.Equals(B.PlayerTransform) &&
        SameInventory(A.Inventory,B.Inventory) && A.CollectedRefs==B.CollectedRefs && SameNPCs(A.NPCs,B.NPCs) &&
        A.Level==B.Level && SameMap(A.Attributes,B.Attributes) && A.bLevelUpPending==B.bLevelUpPending &&
        A.bRestLevelUpOpen==B.bRestLevelUpOpen && SameMap(A.LevelUpAllocations,B.LevelUpAllocations) &&
        A.SE38Stage==B.SE38Stage && A.SE38Done==B.SE38Done && A.SE38Journal==B.SE38Journal &&
        A.bSE38Complete==B.bSE38Complete && SameMap(A.MuseumItems,B.MuseumItems) &&
        A.MuseumContributions==B.MuseumContributions && A.bMuseumTarget==B.bMuseumTarget &&
        A.SE38JournalKeys==B.SE38JournalKeys;
}

bool LoadByOrdinaryMenu(AParityPlayer& P,int32 Slot)
{
    P.OpenPage(EParityPage::Menu);
    P.Choose(2);
    if(P.Page!=EParityPage::Load || !P.SelectSlot(Slot) || !P.Confirm() || P.Page!=EParityPage::LoadConfirm) return false;
    return P.Confirm() && P.Page==EParityPage::Play && P.LoadedSlot==Slot;
}

bool WriteReport(const JObject& Report,const FString& ReportFile)
{
    FString Json;
    const TSharedRef<TJsonWriter<>> Writer=TJsonWriterFactory<>::Create(&Json);
    FJsonSerializer::Serialize(Report,Writer);
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(ReportFile),true);
    return FFileHelper::SaveStringToFile(Json,*ReportFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

bool BackupSlot1(const FString& ReportFile)
{
    TArray<uint8> Bytes;
    const FString SlotPath=FPaths::ProjectSavedDir()/TEXT("SaveGames/OblivionParitySlot1.sav");
    const FString BackupPath=FPaths::GetPath(ReportFile)/TEXT("slot1-before-migration.sav");
    return FFileHelper::LoadFileToArray(Bytes,*SlotPath) && FFileHelper::SaveArrayToFile(Bytes,*BackupPath);
}
}

void RunParitySkillsScenario(AParityPlayer& P,const FString& Phase,const FString& ReportFile)
{
    JObject Report=MakeShared<FJsonObject>();
    UParityState* State=P.State();
    const TArray<FParitySkill> Expected=UParityState::ObservedNewGameSkillRanks();
    Report->SetNumberField(TEXT("schema"),1);
    Report->SetStringField(TEXT("phase"),Phase);
    Report->SetStringField(TEXT("engine"),FEngineVersion::Current().ToString());
    Report->SetStringField(TEXT("save_dir"),FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()));

    if(Phase==TEXT("skills-write"))
    {
        State->NewGame();
        const bool bTravel=P.Travel(TEXT("0002C1C1"));
        const bool bBaseline=SameSkills(State->GetSnapshot().Skills,Expected);
        FParityItem Fixture;
        Fixture.RefKey=TEXT("fixture:skills-save-roundtrip-apple");
        Fixture.BaseKey=TEXT("0003365D");
        Fixture.DisplayName=TEXT("Apple");
        const bool bInventoryAdded=State->AddItem(Fixture);

        P.OpenPage(EParityPage::Menu);
        P.Choose(5);
        const bool bSkillsMenu=P.Page==EParityPage::Skills && SameSkills(State->GetSnapshot().Skills,Expected);
        P.Cancel();
        const bool bReturnedToMenu=P.Page==EParityPage::Menu;
        P.Choose(1);
        const bool bSaveMenu=P.Page==EParityPage::Save && P.SelectSlot(1) && P.Confirm();
        State->State.Skills=HeldOutObservedDungeonSkills();
        State->State.SkillSchemaVersion=1;
        P.OpenPage(EParityPage::Menu);
        P.Choose(1);
        const bool bAlternateSaveMenu=P.Page==EParityPage::Save && P.SelectSlot(2) && P.Confirm();
        const bool bPass=bTravel && bBaseline && bInventoryAdded && bSkillsMenu && bReturnedToMenu && bSaveMenu && bAlternateSaveMenu;
        Report->SetBoolField(TEXT("passed"),bPass);
        Report->SetBoolField(TEXT("baseline_matches_observed_stock"),bBaseline);
        Report->SetBoolField(TEXT("menu_number_5_opens_skills"),bSkillsMenu);
        Report->SetBoolField(TEXT("skills_page_returns_to_menu"),bReturnedToMenu);
        Report->SetBoolField(TEXT("ordinary_menu_save_slot1_baseline_succeeded"),bSaveMenu);
        Report->SetBoolField(TEXT("ordinary_menu_save_slot2_held_out_stock_fixture_succeeded"),bAlternateSaveMenu);
        Report->SetStringField(TEXT("player_cell"),State->GetSnapshot().PlayerCell);
        Report->SetNumberField(TEXT("level"),State->GetSnapshot().Level);
        Report->SetArrayField(TEXT("slot1_baseline_skills"),SkillsJson(Expected));
        Report->SetArrayField(TEXT("held_out_observed_dungeon_skills"),SkillsJson(HeldOutObservedDungeonSkills()));
        Report->SetArrayField(TEXT("inventory"),InventoryJson(State->GetSnapshot().Inventory));
        Report->SetStringField(TEXT("inventory_fixture_ref"),Fixture.RefKey);
    }
    else if(Phase==TEXT("skills-read"))
    {
        const bool bLoadedBaseline=LoadByOrdinaryMenu(P,1);
        const FParitySnapshot BaselineLoaded=State->GetSnapshot();
        const bool bBaselineSkills=SameSkills(BaselineLoaded.Skills,Expected);
        const bool bInventory=BaselineLoaded.Inventory.Num()==1 && BaselineLoaded.Inventory[0].RefKey==TEXT("fixture:skills-save-roundtrip-apple") &&
            BaselineLoaded.Inventory[0].BaseKey==TEXT("0003365D") && BaselineLoaded.Inventory[0].DisplayName==TEXT("Apple");
        const bool bLoadedAlternate=LoadByOrdinaryMenu(P,2);
        const FParitySnapshot& AlternateLoaded=State->GetSnapshot();
        const bool bAlternateSkills=SameSkills(AlternateLoaded.Skills,HeldOutObservedDungeonSkills());
        const bool bPass=bLoadedBaseline && bBaselineSkills && bInventory && BaselineLoaded.PlayerCell==TEXT("0002C1C1") &&
            bLoadedAlternate && bAlternateSkills && AlternateLoaded.SkillSchemaVersion==1;
        Report->SetBoolField(TEXT("passed"),bPass);
        Report->SetBoolField(TEXT("ordinary_menu_load_slot1_baseline_succeeded"),bLoadedBaseline);
        Report->SetBoolField(TEXT("slot1_all_21_keyed_ranks_match"),bBaselineSkills);
        Report->SetBoolField(TEXT("ordinary_menu_load_slot2_held_out_stock_fixture_succeeded"),bLoadedAlternate);
        Report->SetBoolField(TEXT("slot2_all_21_keyed_ranks_match"),bAlternateSkills);
        Report->SetBoolField(TEXT("inventory_fixture_preserved"),bInventory);
        Report->SetNumberField(TEXT("loaded_slot"),P.LoadedSlot);
        Report->SetStringField(TEXT("player_cell"),AlternateLoaded.PlayerCell);
        Report->SetNumberField(TEXT("level"),AlternateLoaded.Level);
        Report->SetNumberField(TEXT("skill_schema_version"),AlternateLoaded.SkillSchemaVersion);
        Report->SetArrayField(TEXT("slot1_baseline_skills"),SkillsJson(BaselineLoaded.Skills));
        Report->SetArrayField(TEXT("slot2_held_out_stock_skills"),SkillsJson(AlternateLoaded.Skills));
        Report->SetArrayField(TEXT("inventory"),InventoryJson(AlternateLoaded.Inventory));
        Report->SetStringField(TEXT("held_out_source_save_sha256"),TEXT("38885f935f6dcae3620c2239aba813f94d0fe2a3ffa9a118e052789a0bee1cd2"));
    }
    else if(Phase==TEXT("skills-legacy"))
    {
        const UParitySaveGame* Existing=Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(TEXT("OblivionParitySlot1"),0));
        const bool bOldSlot=Existing && Existing->FormatVersion==1 && Existing->Snapshot.SkillSchemaVersion==0 && Existing->Snapshot.Skills.IsEmpty();
        const FParitySnapshot Original=bOldSlot?Existing->Snapshot:FParitySnapshot();
        const bool bBackedUp=bOldSlot && BackupSlot1(ReportFile);
        const bool bLoaded=bOldSlot && LoadByOrdinaryMenu(P,1);
        const FParitySnapshot& Migrated=State->GetSnapshot();
        const bool bBaseline=bLoaded && SameSkills(Migrated.Skills,Expected);
        const bool bPreserved=bLoaded && SameNonSkillSnapshot(Original,Migrated);
        Report->SetBoolField(TEXT("passed"),bOldSlot && bBackedUp && bLoaded && bBaseline && bPreserved);
        Report->SetBoolField(TEXT("preexisting_v1_slot_has_no_skill_array"),bOldSlot);
        Report->SetBoolField(TEXT("original_slot_bytes_backed_up_for_comparison"),bBackedUp);
        Report->SetBoolField(TEXT("ordinary_menu_load_succeeded"),bLoaded);
        Report->SetBoolField(TEXT("legacy_slot_migrated_to_observed_baseline"),bBaseline);
        Report->SetBoolField(TEXT("all_non_skill_snapshot_fields_preserved"),bPreserved);
        Report->SetStringField(TEXT("player_cell"),Migrated.PlayerCell);
        Report->SetNumberField(TEXT("level"),Migrated.Level);
        Report->SetArrayField(TEXT("skills"),SkillsJson(Migrated.Skills));
        Report->SetArrayField(TEXT("inventory"),InventoryJson(Migrated.Inventory));
    }
    else if(Phase==TEXT("skills-continue"))
    {
        State->NewGame();
        const bool bTravel=P.Travel(TEXT("0002C1C1"));
        P.OpenPage(EParityPage::Menu); P.Choose(1);
        const bool bSavedSlot1=P.Page==EParityPage::Save && P.SelectSlot(1) && P.Confirm();
        const UParitySaveGame* Good=Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(TEXT("OblivionParitySlot1"),0));
        const bool bGood=Good && Good->FormatVersion==1 && Good->Snapshot.SkillSchemaVersion==1 && SameSkills(Good->Snapshot.Skills,Expected);
        const FString Slot1Path=FPaths::ProjectSavedDir()/TEXT("SaveGames/OblivionParitySlot1.sav");
        const FString Slot1Backup=FPaths::GetPath(ReportFile)/TEXT("slot1-before-continue.sav");
        TArray<uint8> Slot1Bytes;
        const bool bBackedUp=bGood && FFileHelper::LoadFileToArray(Slot1Bytes,*Slot1Path) && FFileHelper::SaveArrayToFile(Slot1Bytes,*Slot1Backup);

        UParitySaveGame* Invalid=Cast<UParitySaveGame>(UGameplayStatics::CreateSaveGameObject(UParitySaveGame::StaticClass()));
        if(Invalid && bGood) {
            Invalid->Snapshot=Good->Snapshot;
            Invalid->Snapshot.SkillSchemaVersion=99;
            Invalid->SavedAtUtcTicks=Good->SavedAtUtcTicks+1000000000;
            Invalid->PreviewSchemaVersion=Good->PreviewSchemaVersion;
            Invalid->PreviewLevel=Good->PreviewLevel;
            Invalid->PreviewLocationKey=Good->PreviewLocationKey;
            Invalid->PreviewLocationLabel=Good->PreviewLocationLabel;
        }
        const bool bInvalidSaved=Invalid && bGood && UGameplayStatics::SaveGameToSlot(Invalid,TEXT("OblivionParitySlot2"),0);
        const bool bNewerInvalidSaved=bInvalidSaved && Invalid->SavedAtUtcTicks>Good->SavedAtUtcTicks;
        P.OpenPage(EParityPage::Title);
        P.Choose(1);
        const bool bContinued=P.Confirm();
        const bool bLoadedOldestValid=bContinued && P.LoadedSlot==1 && SameSkills(State->GetSnapshot().Skills,Expected);
        const FParitySnapshot BeforeReject=State->GetSnapshot();
        const bool bBadLoadRejected=bInvalidSaved && !State->LoadSlot(2);
        const bool bNoMutationOnReject=bBadLoadRejected && SameSkills(State->GetSnapshot().Skills,BeforeReject.Skills) &&
            State->GetSnapshot().PlayerCell==BeforeReject.PlayerCell && SameInventory(State->GetSnapshot().Inventory,BeforeReject.Inventory);
        Report->SetBoolField(TEXT("passed"),bTravel && bSavedSlot1 && bGood && bBackedUp && bInvalidSaved && bNewerInvalidSaved && bLoadedOldestValid && bNoMutationOnReject);
        Report->SetBoolField(TEXT("older_slot1_saved_normally"),bSavedSlot1);
        Report->SetBoolField(TEXT("newer_slot2_has_unknown_skill_schema"),bNewerInvalidSaved);
        Report->SetNumberField(TEXT("slot1_saved_at_utc_ticks"),Good?double(Good->SavedAtUtcTicks):0.0);
        Report->SetNumberField(TEXT("slot2_invalid_saved_at_utc_ticks"),Invalid?double(Invalid->SavedAtUtcTicks):0.0);
        Report->SetBoolField(TEXT("continue_selected_older_valid_slot1"),bLoadedOldestValid);
        Report->SetBoolField(TEXT("ordinary_load_rejects_unknown_skill_schema"),bBadLoadRejected);
        Report->SetBoolField(TEXT("rejected_load_did_not_mutate_state"),bNoMutationOnReject);
        Report->SetNumberField(TEXT("loaded_slot"),P.LoadedSlot);
        Report->SetStringField(TEXT("slot1_backup"),Slot1Backup);
        Report->SetStringField(TEXT("player_cell"),State->GetSnapshot().PlayerCell);
        Report->SetArrayField(TEXT("skills"),SkillsJson(State->GetSnapshot().Skills));
    }
    else
    {
        Report->SetBoolField(TEXT("passed"),false);
        Report->SetStringField(TEXT("error"),TEXT("unknown player-skills scenario phase"));
    }
    bool bPassed=false;
    Report->TryGetBoolField(TEXT("passed"),bPassed);
    const bool bReportSaved=WriteReport(Report,ReportFile);
    FPlatformMisc::RequestExitWithStatus(false,bPassed && bReportSaved ? 0 : 3);
}
