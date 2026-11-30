#include "ParityScenario.h"
#include "ParityGame.h"
#include "ParityState.h"
#include "ParityAtlas.h"
#include "ParityTerrain.h"
#include "ParityOwnershipDecision.h"
#include "ParityPlacedActor.h"
#include "ParityMovement.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include <limits>
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/App.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Camera/CameraComponent.h"
#include "TimerManager.h"
#include "UnrealClient.h"
#include "Engine/GameViewportClient.h"
#include "DynamicRHI.h"

namespace
{
using JObject = TSharedRef<FJsonObject>;
using JValues = TArray<TSharedPtr<FJsonValue>>;
JValues Coordinates(const FVector& V)
{
    return {MakeShared<FJsonValueNumber>(V.X),MakeShared<FJsonValueNumber>(V.Y),MakeShared<FJsonValueNumber>(V.Z)};
}
JObject Observation(AParityPlayer& P)
{
    const auto& S=P.State()->GetSnapshot();
    JObject J=MakeShared<FJsonObject>();
    J->SetStringField(TEXT("cell"),P.Scene->CurrentCellKey);
    J->SetNumberField(TEXT("level"),S.Level);
    J->SetNumberField(TEXT("contributions"),S.MuseumContributions);
    J->SetNumberField(TEXT("collected_refs"),S.CollectedRefs.Num());
    int32 Placed=0;
    for(int32 Oddity=1; Oddity<=12; ++Oddity) if(S.MuseumItems.FindRef(Oddity)==3) ++Placed;
    J->SetNumberField(TEXT("placed"),Placed);
    J->SetNumberField(TEXT("stage"),S.SE38Stage);
    J->SetBoolField(TEXT("done190"),S.SE38Done.Contains(190));
    J->SetBoolField(TEXT("done200"),S.SE38Done.Contains(200));
    J->SetBoolField(TEXT("complete"),S.bSE38Complete);
    J->SetNumberField(TEXT("slot"),P.LoadedSlot);
    J->SetNumberField(TEXT("selected_slot"),P.SelectedSlot);
    J->SetNumberField(TEXT("page"),int32(P.Page));
    J->SetNumberField(TEXT("load_confirmation_choice"),P.LoadConfirmChoice);
    J->SetArrayField(TEXT("xyz"),Coordinates(P.GetActorLocation()));
    J->SetArrayField(TEXT("state_xyz"),Coordinates(S.PlayerTransform.GetLocation()));
    JValues Journal, Inventory, NPCs, Targets;
    for(const FString& Entry:S.SE38Journal) Journal.Add(MakeShared<FJsonValueString>(Entry));
    for(const FParityItem& Item:S.Inventory) {
        auto I=MakeShared<FJsonObject>();
        I->SetStringField(TEXT("ref"),Item.RefKey); I->SetStringField(TEXT("base"),Item.BaseKey);
        I->SetStringField(TEXT("owner"),Item.OwnerKey); I->SetStringField(TEXT("display"),Item.DisplayName);
        Inventory.Add(MakeShared<FJsonValueObject>(I));
    }
    for(const auto& N:S.NPCs) {
        auto I=MakeShared<FJsonObject>(); I->SetStringField(TEXT("ref"),N.RefKey); I->SetStringField(TEXT("cell"),N.Cell);
        I->SetBoolField(TEXT("dead"),N.bDead); I->SetNumberField(TEXT("health"),N.Health);
        NPCs.Add(MakeShared<FJsonValueObject>(I));
    }
    for(const auto& T:P.Scene->GetTargets()) Targets.Add(MakeShared<FJsonValueString>(T.RefKey));
    J->SetArrayField(TEXT("inventory"),Inventory); J->SetArrayField(TEXT("journal"),Journal);
    J->SetArrayField(TEXT("npcs"),NPCs); J->SetArrayField(TEXT("targets"),Targets);
    auto Attr=MakeShared<FJsonObject>(); for(const auto& KV:S.Attributes) Attr->SetNumberField(KV.Key,KV.Value);
    J->SetObjectField(TEXT("attributes"),Attr);
    return J;
}
int32 Wedges(AParityPlayer& P)
{
    int32 Count=0;
    for(const auto& Item:P.State()->GetSnapshot().Inventory) if(Item.BaseKey==TEXT("00033668")) ++Count;
    return Count;
}
bool Approach(AParityPlayer& P, const FString& Ref)
{
    for (const auto& T:P.Scene->GetTargets()) {
        if(T.RefKey!=Ref) continue;
        const FVector Offset(-90,0,-60);
        P.RestorePose(FTransform(FRotator::ZeroRotator,T.Location+Offset));
        return true;
    }
    return false;
}
JObject SnapshotRecord(const FParitySnapshot& S)
{
    auto Transform=[](const FTransform& T) {
        JObject O=MakeShared<FJsonObject>();
        O->SetArrayField(TEXT("location"),Coordinates(T.GetLocation()));
        O->SetArrayField(TEXT("rotation"),Coordinates(FVector(T.Rotator().Pitch,T.Rotator().Yaw,T.Rotator().Roll)));
        O->SetArrayField(TEXT("scale"),Coordinates(T.GetScale3D()));
        return O;
    };
    JObject J=MakeShared<FJsonObject>();
    J->SetNumberField(TEXT("format_version"),1);
    J->SetStringField(TEXT("player_cell"),S.PlayerCell);
    J->SetObjectField(TEXT("player_transform"),Transform(S.PlayerTransform));
    J->SetNumberField(TEXT("level"),S.Level);
    J->SetNumberField(TEXT("skill_schema_version"),S.SkillSchemaVersion);
    J->SetNumberField(TEXT("training_state_schema_version"),S.TrainingStateSchemaVersion);
    J->SetNumberField(TEXT("player_gold"),S.PlayerGold);
    J->SetNumberField(TEXT("training_level"),S.TrainingLevel);
    J->SetNumberField(TEXT("training_lessons_used_this_level"),S.TrainingLessonsUsedThisLevel);
    J->SetNumberField(TEXT("progression_state_schema_version"),S.ProgressionStateSchemaVersion);
    J->SetNumberField(TEXT("leveling_experience_pool"),S.LevelingExperiencePool);
    J->SetNumberField(TEXT("legacy_pending_level_awards"),S.LegacyPendingLevelAwards);
    J->SetBoolField(TEXT("level_up_pending"),S.bLevelUpPending);
    J->SetBoolField(TEXT("rest_level_up_open"),S.bRestLevelUpOpen);
    J->SetNumberField(TEXT("se38_stage"),S.SE38Stage);
    J->SetBoolField(TEXT("se38_complete"),S.bSE38Complete);
    J->SetNumberField(TEXT("museum_contributions"),S.MuseumContributions);
    J->SetBoolField(TEXT("museum_target"),S.bMuseumTarget);
    J->SetNumberField(TEXT("game_weekday"),S.GameWeekday);
    J->SetNumberField(TEXT("game_minute_of_day"),S.GameMinuteOfDay);
    J->SetNumberField(TEXT("game_clock_remainder_seconds"),S.GameClockRemainderSeconds);
    J->SetNumberField(TEXT("schedule_reevaluation_count"),S.ScheduleReevaluationCount);
    auto IntMap=[](const TMap<FString,int32>& Map) {
        JObject O=MakeShared<FJsonObject>(); for(const auto& KV:Map) O->SetNumberField(KV.Key,KV.Value); return O;
    };
    J->SetObjectField(TEXT("attributes"),IntMap(S.Attributes));
    J->SetObjectField(TEXT("level_up_allocations"),IntMap(S.LevelUpAllocations));
    J->SetObjectField(TEXT("quest_stages"),IntMap(S.QuestStages));
    JObject MuseumItems=MakeShared<FJsonObject>(); for(const auto& KV:S.MuseumItems) MuseumItems->SetNumberField(FString::FromInt(KV.Key),KV.Value);
    J->SetObjectField(TEXT("museum_items"),MuseumItems);
    JValues Skills,Inventory,NPCs,Collected,QuestDone,Journal,JournalKeys;
    for(const FParitySkill& Skill:S.Skills) { JObject O=MakeShared<FJsonObject>(); O->SetStringField(TEXT("key"),Skill.SkillKey); O->SetNumberField(TEXT("rank"),Skill.Rank); Skills.Add(MakeShared<FJsonValueObject>(O)); }
    for(const FParityItem& Item:S.Inventory) { JObject O=MakeShared<FJsonObject>(); O->SetStringField(TEXT("ref"),Item.RefKey); O->SetStringField(TEXT("base"),Item.BaseKey); O->SetStringField(TEXT("owner"),Item.OwnerKey); O->SetStringField(TEXT("display"),Item.DisplayName); Inventory.Add(MakeShared<FJsonValueObject>(O)); }
    for(const FParityNPC& NPC:S.NPCs) { JObject O=MakeShared<FJsonObject>(); O->SetStringField(TEXT("ref"),NPC.RefKey); O->SetStringField(TEXT("base"),NPC.BaseKey); O->SetStringField(TEXT("cell"),NPC.Cell); O->SetObjectField(TEXT("transform"),Transform(NPC.Transform)); O->SetNumberField(TEXT("health"),NPC.Health); O->SetBoolField(TEXT("dead"),NPC.bDead); O->SetStringField(TEXT("active_package"),NPC.ActivePackageKey); NPCs.Add(MakeShared<FJsonValueObject>(O)); }
    for(const FString& Ref:S.CollectedRefs) Collected.Add(MakeShared<FJsonValueString>(Ref));
    for(const int32 Stage:S.SE38Done) QuestDone.Add(MakeShared<FJsonValueNumber>(Stage));
    for(const FString& Entry:S.SE38Journal) Journal.Add(MakeShared<FJsonValueString>(Entry));
    for(const FString& Key:S.SE38JournalKeys) JournalKeys.Add(MakeShared<FJsonValueString>(Key));
    J->SetArrayField(TEXT("skills"),Skills); J->SetArrayField(TEXT("inventory"),Inventory); J->SetArrayField(TEXT("npcs"),NPCs);
    J->SetArrayField(TEXT("collected_refs"),Collected); J->SetArrayField(TEXT("se38_done"),QuestDone);
    J->SetArrayField(TEXT("se38_journal"),Journal); J->SetArrayField(TEXT("se38_journal_keys"),JournalKeys);
    return J;
}
bool TravelAtlasViaMenu(AParityPlayer& P,const FString& Cell)
{
    P.OpenPage(EParityPage::Travel); P.Choose(6);
    if(P.Page!=EParityPage::Atlas) return false;
    const int32 Wanted=P.AtlasCells.IndexOfByKey(Cell);
    if(Wanted==INDEX_NONE) return false;
    while(P.AtlasIndex<Wanted) P.Choose(2);
    while(P.AtlasIndex>Wanted) P.Choose(1);
    return P.Confirm() && P.Page==EParityPage::Play && P.Scene->CurrentCellKey==(FString(TEXT("Atlas:"))+Cell);
}
bool WalkToTargetWithMovement(AParityPlayer& P,const FString& Ref,int32& OutSteps,FVector& OutStart,FVector& OutEnd)
{
    const TArray<FParityTarget> Targets=P.Scene->GetTargets();
    const FParityTarget* Target=Targets.FindByPredicate([&](const FParityTarget& T){return T.RefKey==Ref;});
    if(!Target) return false;
    OutStart=P.GetActorLocation();
    const FVector Goal=Target->Location+FVector(-85.f,0.f,-60.f);
    UParityMovement* Movement=Cast<UParityMovement>(P.GetCharacterMovement());
    if(!Movement) return false;
    for(OutSteps=0; OutSteps<1800; ++OutSteps)
    {
        const FVector Current=P.GetActorLocation();
        FVector Delta=Goal-Current; Delta.Z=0.f;
        if(Delta.Size2D()<=80.f) break;
        P.AddMovementInput(Delta.GetSafeNormal2D(),1.f);
        Movement->AdvanceMovementForScenario(1.f/120.f);
        if(UCameraComponent* Camera=P.FindComponentByClass<UCameraComponent>()) Camera->UpdateComponentToWorld();
    }
    Movement->StopMovementImmediately();
    OutEnd=P.GetActorLocation();
    const FVector Remaining=Goal-OutEnd;
    return Remaining.Size2D()<=140.f;
}
bool WalkRouteWithMovement(AParityPlayer& P,const TArray<FVector>& Route,int32& OutSteps,TArray<FVector>& OutNodePositions)
{
    OutSteps=0; OutNodePositions.Reset();
    UParityMovement* Movement=Cast<UParityMovement>(P.GetCharacterMovement());
    if(!Movement || Route.IsEmpty()) return false;
    bool bReachedAll=true;
    for(const FVector& Waypoint:Route)
    {
        bool bReached=false;
        for(int32 SegmentStep=0;SegmentStep<1800;++SegmentStep)
        {
            const FVector Current=P.GetActorLocation();
            FVector Delta=Waypoint-Current; Delta.Z=0.f;
            if(Delta.Size2D()<=55.f) { bReached=true; break; }
            P.AddMovementInput(Delta.GetSafeNormal2D(),1.f);
            Movement->AdvanceMovementForScenario(1.f/120.f);
            if(UCameraComponent* Camera=P.FindComponentByClass<UCameraComponent>()) Camera->UpdateComponentToWorld();
            ++OutSteps;
        }
        Movement->StopMovementImmediately();
        OutNodePositions.Add(P.GetActorLocation());
        if(!bReached) { bReachedAll=false; break; }
    }
    return bReachedAll;
}
bool AimAndUseRef(AParityPlayer& P,const FString& Ref,FString& OutPrompt,FParityTarget& OutHit,bool& OutAimed)
{
    const TArray<FParityTarget> Targets=P.Scene->GetTargets();
    const FParityTarget* Target=Targets.FindByPredicate([&](const FParityTarget& T){return T.RefKey==Ref;});
    if(!Target) return false;
    if(const UCameraComponent* Camera=P.FindComponentByClass<UCameraComponent>())
        if(AController* Controller=P.GetController()) Controller->SetControlRotation((Target->Location-Camera->GetComponentLocation()).Rotation());
    OutAimed=P.Aim(OutHit) && OutHit.RefKey==Ref;
    OutPrompt=OutAimed?P.Prompt():FString();
    return OutAimed && P.Use();
}
TArray<FVector> FloatOrangePath(bool bFirst)
{
    // Authored PGRD 01571B route from normal portal 0355F0 in review/shared-systems-audit/actor-source-pathgrid-02.json.
    if(bFirst) return {FVector(-516.650528f,516.637153f,122.370669f),FVector(-298.670948f,504.327734f,-3.359331f),
        FVector(-216.158499f,622.002719f,-3.359331f),FVector(-39.727836f,816.584811f,2.355669f),
        FVector(105.410383f,784.858379f,2.355669f),FVector(261.345443f,815.927130f,-3.359331f)};
    return {FVector(-516.650528f,516.637153f,122.370669f),FVector(-298.670948f,504.327734f,-3.359331f),
        FVector(-216.158499f,622.002719f,-3.359331f),FVector(-39.727836f,816.584811f,2.355669f)};
}
TArray<FVector> MuseumUnaAuthoredPath()
{
    // Winning Oblivion.esm PGRD 013143 route, ref-grounded through ordinary capsule movement.
    return {FVector(-54.601376f,-12.879908f,-44.938755f),FVector(-194.956094f,-11.133452f,-44.938755f),
        FVector(-573.606935f,-94.260308f,-44.938755f),FVector(-910.562806f,-334.934004f,-44.938755f),
        FVector(-1171.228539f,-328.266736f,-44.938755f),FVector(-1605.339099f,-338.652469f,-273.538755f),
        FVector(-1608.516661f,106.229964f,-476.421255f),FVector(-1405.208545f,113.147093f,-476.421255f),
        FVector(-1384.168840f,-24.025874f,-507.853755f),FVector(-1256.700080f,-126.790379f,-593.578755f),
        FVector(-1093.064734f,-95.677089f,-687.876255f),FVector(-1047.800549f,129.316642f,-770.743755f),
        FVector(-835.851800f,66.662758f,-770.743755f)};
}
TArray<FVector> UlfgarAuthoredPath()
{
    // Winning Oblivion.esm PGRD 0308E3 route for ref 00BC82.
    return {FVector(-344.345188f,-985.222974f,243.885196f),FVector(-176.545939f,-933.887855f,241.027696f),
        FVector(4.524786f,-954.167467f,241.027696f),FVector(127.929241f,-1156.248683f,241.027696f)};
}
bool TitleLoadSlot(AParityPlayer& P,int32 Slot)
{
    P.OpenPage(EParityPage::Title);
    if(!P.SelectTitleOption(3) || !P.Confirm() || P.Page!=EParityPage::TitleLoad ||
       !P.SelectSlot(Slot) || !P.Confirm() || P.Page!=EParityPage::TitleLoadConfirm ||
       P.TitleLoadConfirmChoice!=0 || !P.Confirm()) return false;
    return P.Page==EParityPage::Play && P.LoadedSlot==Slot && P.State()->GetSnapshot().PlayerCell==P.Scene->CurrentCellKey;
}
bool AddLivePoseReadback(AParityPlayer& P,const FParitySnapshot& Snapshot,JObject Report,const TCHAR* Prefix)
{
    const FString Name(Prefix);
    const FVector LivePosition=P.GetActorLocation();
    const FRotator LiveActorRotation=P.GetActorRotation();
    const FRotator LiveControlRotation=P.GetControlRotation();
    const FVector SavedPosition=Snapshot.PlayerTransform.GetLocation();
    const FRotator SavedRotation=Snapshot.PlayerTransform.Rotator();
    const FVector Delta=LivePosition-SavedPosition;
    const bool PositionMatches=FMath::Abs(Delta.X)<0.01 && FMath::Abs(Delta.Y)<0.01 && FMath::Abs(Delta.Z)<0.01 && Delta.Size()<=0.1;
    const bool ActorYawMatches=FMath::Abs(FMath::FindDeltaAngleDegrees(LiveActorRotation.Yaw,SavedRotation.Yaw))<0.01;
    const bool bFinite=!LivePosition.ContainsNaN() && FMath::IsFinite(LiveActorRotation.Yaw) &&
        FMath::IsFinite(LiveControlRotation.Pitch) && FMath::IsFinite(LiveControlRotation.Yaw) && FMath::IsFinite(LiveControlRotation.Roll);
    Report->SetArrayField(Name+TEXT("_live_actor_location_cm"),Coordinates(LivePosition));
    Report->SetArrayField(Name+TEXT("_live_actor_rotation_degrees"),Coordinates(FVector(LiveActorRotation.Pitch,LiveActorRotation.Yaw,LiveActorRotation.Roll)));
    Report->SetArrayField(Name+TEXT("_live_control_rotation_degrees"),Coordinates(FVector(LiveControlRotation.Pitch,LiveControlRotation.Yaw,LiveControlRotation.Roll)));
    Report->SetArrayField(Name+TEXT("_snapshot_player_location_cm"),Coordinates(SavedPosition));
    Report->SetArrayField(Name+TEXT("_snapshot_player_rotation_degrees"),Coordinates(FVector(SavedRotation.Pitch,SavedRotation.Yaw,SavedRotation.Roll)));
    Report->SetArrayField(Name+TEXT("_live_minus_snapshot_location_cm"),Coordinates(Delta));
    Report->SetNumberField(Name+TEXT("_live_actor_yaw_error_degrees"),FMath::FindDeltaAngleDegrees(LiveActorRotation.Yaw,SavedRotation.Yaw));
    Report->SetBoolField(Name+TEXT("_live_position_matches_snapshot"),PositionMatches);
    Report->SetBoolField(Name+TEXT("_live_actor_yaw_matches_snapshot"),ActorYawMatches);
    Report->SetBoolField(Name+TEXT("_live_pose_matches_snapshot"),bFinite && PositionMatches && ActorYawMatches);
    return bFinite && PositionMatches && ActorYawMatches;
}
void Geometry(AParityPlayer& P, JObject Report)
{
    TArray<UProceduralMeshComponent*> Meshes;
    P.Scene->GetComponents(Meshes);
    int64 VisualTriangles=0; int32 CollisionPieces=0;
    for(auto* C:Meshes) {
        if(C->GetCollisionEnabled()!=ECollisionEnabled::NoCollision) ++CollisionPieces;
        else if(const auto* Section=C->GetProcMeshSection(0)) VisualTriangles+=Section->ProcIndexBuffer.Num()/3;
    }
    Report->SetNumberField(TEXT("visual_triangles"),VisualTriangles);
    Report->SetNumberField(TEXT("collision_components"),CollisionPieces);
}
bool MenuAction(AParityPlayer& P,EParityPage Page,int32 Slot)
{
    P.OpenPage(Page);
    if (!P.SelectSlot(Slot) || !P.Confirm()) return false;
    if (Page != EParityPage::Load) return true;
    if (P.Page != EParityPage::LoadConfirm || P.SelectedSlot != Slot || P.LoadConfirmChoice != 0) return false;
    const bool Loaded=P.Confirm();
    return Loaded && P.Page==EParityPage::Play && P.LoadedSlot==Slot;
}
bool InsideExportedGeometryBounds(const FString& Cell, const FVector& Point)
{
    FString Json; TSharedPtr<FJsonObject> Index;
    if (!FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/mesh-index.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Index) || !Index.IsValid()) return false;
    FString File;
    for (const auto& Value:Index->GetArrayField(TEXT("entries")))
    {
        auto O=Value->AsObject();
        if (O && O->GetStringField(TEXT("cell"))==Cell) { O->TryGetStringField(TEXT("file"),File); break; }
    }
    if (File.IsEmpty() || !File.EndsWith(TEXT(".bin"))) return false;
    FString Receipt; TSharedPtr<FJsonObject> Mesh;
    if (!FFileHelper::LoadFileToString(Receipt,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas")/(File.LeftChop(4)+TEXT(".json")))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Receipt),Mesh) || !Mesh.IsValid()) return false;
    const TArray<TSharedPtr<FJsonValue>> *Minimum=nullptr,*Maximum=nullptr;
    if (!Mesh->TryGetArrayField(TEXT("bounds_min"),Minimum) || !Mesh->TryGetArrayField(TEXT("bounds_max"),Maximum) ||
        Minimum->Num()<3 || Maximum->Num()<3) return false;
    const FVector Lo((*Minimum)[0]->AsNumber(),(*Minimum)[1]->AsNumber(),(*Minimum)[2]->AsNumber());
    const FVector Hi((*Maximum)[0]->AsNumber(),(*Maximum)[1]->AsNumber(),(*Maximum)[2]->AsNumber());
    return Point.X>=Lo.X && Point.Y>=Lo.Y && Point.Z>=Lo.Z &&
           Point.X<=Hi.X && Point.Y<=Hi.Y && Point.Z<=Hi.Z;
}
}

void RunParityScenario(AParityPlayer& P,const FString& Phase,const FString& ReportFile)
{
    JObject Report=MakeShared<FJsonObject>(), Samples=MakeShared<FJsonObject>();
    Report->SetNumberField(TEXT("schema"),1);
    Report->SetStringField(TEXT("phase"),Phase);
    Report->SetStringField(TEXT("engine"),FEngineVersion::Current().ToString());
    Report->SetStringField(TEXT("save_dir"),FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()));
    Report->SetStringField(TEXT("cell_id"),P.Scene->CurrentCellKey);
    auto Sample=[&](const TCHAR* Label){Samples->SetObjectField(Label,Observation(P));};
    const bool bSharedPhase=Phase==TEXT("shared-write") || Phase==TEXT("shared-read");
    bool bSharedChecksPassed=true;
    auto Flag=[&](const TCHAR* Label,bool Value){
        Report->SetBoolField(Label,Value);
        if (bSharedPhase) bSharedChecksPassed &= Value;
    };
    Geometry(P,Report);
    if (Phase==TEXT("contextualhud")) {
        Report->SetStringField(TEXT("scope"),TEXT("Candidate-only ordinary AParityHUD viewport screenshots; retail positive and negative actor pose copied from paired capture; unowned supplemental item is in the developer WarehouseMisc Atlas cell"));
        Report->SetStringField(TEXT("capture_mode"),TEXT("FScreenshotRequest normal D3D viewport/backbuffer including AParityHUD; no SceneCapture and no Use"));
        const bool Entered=P.Travel(TEXT("0002C1C1"));
        P.OpenPage(EParityPage::Play);
        P.GetCharacterMovement()->DisableMovement();
        const FVector RetailActorPosition(345.0*1.42875,-432.0*1.42875,-211.28*1.42875+90.0);
        const FString OnPath=FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("hud-on-target.png"));
        const FString OffPath=FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("hud-off-target.png"));
        const FString UnownedPath=FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("hud-unowned-heldout.png"));
        Report->SetBoolField(TEXT("adrian_cell_entered"),Entered);
        Report->SetStringField(TEXT("positive_pose_source"),TEXT("retail20-pose: xyz 345,432,-211.28 TES; heading 86.03; pitch 40.93"));
        Report->SetStringField(TEXT("negative_pose_source"),TEXT("retail17-off-target-pose: same xyz; heading 84.68; pitch 49.00"));
        Report->SetStringField(TEXT("contextual_title_font_mapping"),TEXT("Kingthings Petrock Pro: cooked Regular-Bold typeface key; exact recovered OTTO payload"));
        Report->SetStringField(TEXT("contextual_numeric_font_mapping"),TEXT("Robinson Medium: exact recovered OTTO payload for value/weight and bound-action labels"));
        Report->SetStringField(TEXT("contextual_key_binding_scope"),TEXT("E is the existing AParityPlayer SetupPlayerInputComponent binding to Activate/Use; no rebind UI exists"));
        bool bHudAssetsLoaded=false;
        if (APlayerController* PC=Cast<APlayerController>(P.GetController()))
            if (AParityHUD* ItemHud=Cast<AParityHUD>(PC->GetHUD())) {
                bHudAssetsLoaded=ItemHud->EnsureContextualItemAssetsLoaded();
                Report->SetStringField(TEXT("contextual_asset_diagnostics_initial"),ItemHud->GetContextualAssetDiagnostics());
            }
        Report->SetBoolField(TEXT("contextual_assets_loaded"),bHudAssetsLoaded);
        auto RecordAim=[Report](const TCHAR* Prefix,bool Aimed,const FParityTarget& Target,const FString& Prompt) mutable {
            const FString FieldPrefix(Prefix);
            Report->SetBoolField(FieldPrefix+TEXT("_aimed"),Aimed);
            Report->SetStringField(FieldPrefix+TEXT("_prompt"),Prompt);
            Report->SetStringField(FieldPrefix+TEXT("_ref"),Aimed?Target.RefKey:TEXT(""));
            Report->SetStringField(FieldPrefix+TEXT("_base"),Aimed?Target.BaseKey:TEXT(""));
            Report->SetStringField(FieldPrefix+TEXT("_name"),Aimed?Target.DisplayName:TEXT(""));
            Report->SetStringField(FieldPrefix+TEXT("_action"),Aimed?Target.PromptAction:TEXT(""));
            Report->SetBoolField(FieldPrefix+TEXT("_has_item_metadata"),Aimed && Target.bHasItemMetadata);
            if (Aimed) {
                Report->SetNumberField(FieldPrefix+TEXT("_weight"),Target.Weight);
                Report->SetNumberField(FieldPrefix+TEXT("_value"),Target.Value);
                Report->SetStringField(FieldPrefix+TEXT("_owner"),Target.OwnerKey);
            }
        };
        AParityPlayer* Player=&P;
        auto AddCamera=[Report,Player](const TCHAR* Prefix) mutable {
            const FString FieldPrefix(Prefix);
            if (const UCameraComponent* Camera=Player->FindComponentByClass<UCameraComponent>()) {
                Report->SetArrayField(FieldPrefix+TEXT("_camera_world_cm"),Coordinates(Camera->GetComponentLocation()));
                Report->SetNumberField(FieldPrefix+TEXT("_camera_fov"),Camera->FieldOfView);
            }
            const FString Rhi=GDynamicRHI?FString(GDynamicRHI->GetName()):TEXT("");
            Report->SetStringField(TEXT("rhi"),Rhi); Report->SetBoolField(TEXT("d3d11_rhi"),Rhi==TEXT("D3D11"));
        };
        auto AddPlayerPose=[Report,Player](const TCHAR* Prefix) mutable {
            const FString FieldPrefix(Prefix);
            Report->SetArrayField(FieldPrefix+TEXT("_actor_world_cm"),Coordinates(Player->GetActorLocation()));
            const FRotator Rotation=Player->GetControlRotation();
            Report->SetArrayField(FieldPrefix+TEXT("_control_pitch_yaw_roll"),Coordinates(FVector(Rotation.Pitch,Rotation.Yaw,Rotation.Roll)));
        };
        auto SaveAndExit=[Report,ReportFile]() mutable {
            FString Json; FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
            const bool Saved=FFileHelper::SaveStringToFile(Json,*ReportFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            FPlatformMisc::RequestExitWithStatus(false,Saved?0:3);
        };
        FTimerHandle OnTimer;
        Player->GetWorld()->GetTimerManager().SetTimer(OnTimer,FTimerDelegate::CreateLambda([Player,Report,ReportFile,RetailActorPosition,OnPath,OffPath,UnownedPath,RecordAim,AddCamera,AddPlayerPose,SaveAndExit]() mutable {
            Player->RestorePose(FTransform(FRotator(-40.93,86.03-90.0,0),RetailActorPosition));
            FParityTarget OnTarget; const bool OnAim=Player->Aim(OnTarget);
            RecordAim(TEXT("on_target"),OnAim,OnTarget,Player->Prompt()); AddCamera(TEXT("on_target")); AddPlayerPose(TEXT("on_target"));
            Report->SetStringField(TEXT("on_target_frame"),OnPath);
            FScreenshotRequest::RequestScreenshot(OnPath,false,false);
            FTimerHandle OffTimer;
            Player->GetWorld()->GetTimerManager().SetTimer(OffTimer,FTimerDelegate::CreateLambda([Player,Report,ReportFile,RetailActorPosition,OnPath,OffPath,UnownedPath,RecordAim,AddCamera,AddPlayerPose,SaveAndExit]() mutable {
                Player->RestorePose(FTransform(FRotator(-49.00,84.68-90.0,0),RetailActorPosition));
                FParityTarget OffTarget; const bool OffAim=Player->Aim(OffTarget);
                RecordAim(TEXT("off_target"),OffAim,OffTarget,Player->Prompt()); AddCamera(TEXT("off_target")); AddPlayerPose(TEXT("off_target"));
                Report->SetStringField(TEXT("off_target_frame"),OffPath);
                FScreenshotRequest::RequestScreenshot(OffPath,false,false);
                FTimerHandle UnownedTimer;
                Player->GetWorld()->GetTimerManager().SetTimer(UnownedTimer,FTimerDelegate::CreateLambda([Player,Report,ReportFile,OnPath,OffPath,UnownedPath,RecordAim,AddCamera,AddPlayerPose,SaveAndExit]() mutable {
                    const bool WarehouseEntered=Player->Travel(TEXT("Atlas:Oblivion.esm:0008C1"));
                    Report->SetBoolField(TEXT("unowned_developer_cell_entered"),WarehouseEntered);
                    Report->SetStringField(TEXT("unowned_scope"),TEXT("Direct candidate Atlas load of WarehouseMisc, whose only source portal leads to TestingHall; not an ordinary retail route"));
                    Player->OpenPage(EParityPage::Play);
                    const TArray<FParityTarget> StableTargets=Player->Scene->GetTargets();
                    const FParityTarget* Found=StableTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:0A3958");});
                    if (Found) {
                        const FParityTarget Heldout=*Found;
                        Player->RestorePose(FTransform(FRotator::ZeroRotator,Heldout.Location+FVector(-90,0,-60)));
                        FParityTarget UnownedTarget; const bool UnownedAim=Player->Aim(UnownedTarget);
                        RecordAim(TEXT("unowned"),UnownedAim,UnownedTarget,Player->Prompt()); AddCamera(TEXT("unowned")); AddPlayerPose(TEXT("unowned"));
                        Report->SetBoolField(TEXT("unowned_owner_empty"),UnownedTarget.OwnerKey.IsEmpty());
                        Report->SetStringField(TEXT("unowned_target_frame"),UnownedPath);
                        FScreenshotRequest::RequestScreenshot(UnownedPath,false,false);
                    } else {
                        RecordAim(TEXT("unowned"),false,FParityTarget(),FString());
                        Report->SetBoolField(TEXT("unowned_owner_empty"),false);
                    }
                    Report->SetBoolField(TEXT("frame_on_written"),FPaths::FileExists(OnPath));
                    Report->SetBoolField(TEXT("frame_off_written"),FPaths::FileExists(OffPath));
                    FTimerHandle FinishTimer;
                    Player->GetWorld()->GetTimerManager().SetTimer(FinishTimer,FTimerDelegate::CreateLambda([Player,Report,ReportFile,OnPath,OffPath,UnownedPath,SaveAndExit]() mutable {
                        Report->SetBoolField(TEXT("frame_on_written"),FPaths::FileExists(OnPath));
                        Report->SetBoolField(TEXT("frame_off_written"),FPaths::FileExists(OffPath));
                        Report->SetBoolField(TEXT("frame_unowned_written"),FPaths::FileExists(UnownedPath));
                        bool bFontPayloadsResident=false;
                        if (APlayerController* PC=Cast<APlayerController>(Player->GetController()))
                            if (AParityHUD* ItemHud=Cast<AParityHUD>(PC->GetHUD())) {
                                bFontPayloadsResident=ItemHud->HasContextualFontPayloadsResident();
                                Report->SetStringField(TEXT("contextual_asset_diagnostics_final"),ItemHud->GetContextualAssetDiagnostics());
                            }
                        Report->SetBoolField(TEXT("contextual_font_payloads_resident"),bFontPayloadsResident);
                        SaveAndExit();
                    }),2.0f,false);
                }),2.0f,false);
            }),2.0f,false);
        }),1.0f,false);
        return;
    }
    else if(Phase==TEXT("titleseed")) {
        UParityState* S=P.State();
        FParityItem First; First.RefKey=TEXT("fixture:continue-slot-one"); First.BaseKey=TEXT("00033668"); First.DisplayName=TEXT("Slot One Fixture");
        FParityItem Second; Second.RefKey=TEXT("fixture:continue-slot-two"); Second.BaseKey=TEXT("00033669"); Second.DisplayName=TEXT("Slot Two Fixture");
        S->NewGame();
        const bool FirstCell=P.Travel(TEXT("0002C1C1"));
        TMap<FString,int32> FirstAttributes; FirstAttributes.Add(TEXT("Strength"),31);
        const bool FirstProgress=S->SetProgression(2,FirstAttributes);
        const bool FirstItem=S->AddItem(First);
        const bool FirstSaved=FirstCell && FirstProgress && FirstItem && S->SaveSlot(1);
        Report->SetStringField(TEXT("slot1_cell"),P.Scene->CurrentCellKey);
        S->NewGame();
        const bool SecondCell=P.Travel(TEXT("MuseumInspection"));
        TMap<FString,int32> SecondAttributes; SecondAttributes.Add(TEXT("Intelligence"),67);
        const bool SecondProgress=S->SetProgression(5,SecondAttributes);
        const bool SecondItem=S->AddItem(Second);
        const bool SecondSaved=SecondCell && SecondProgress && SecondItem && S->SaveSlot(2);
        Report->SetStringField(TEXT("slot2_cell"),P.Scene->CurrentCellKey);
        Report->SetNumberField(TEXT("slot2_level"),S->GetSnapshot().Level);
        Report->SetStringField(TEXT("slot2_item_ref"),S->GetSnapshot().Inventory.IsEmpty()?FString():S->GetSnapshot().Inventory[0].RefKey);
        Flag(TEXT("distinct_slot1_written"),FirstSaved);
        Flag(TEXT("distinct_slot2_written"),SecondSaved);
        Flag(TEXT("distinct_slot_cells"),P.Scene->CurrentCellKey!=TEXT("0002C1C1"));
        Flag(TEXT("distinct_slot_progression"),S->GetSnapshot().Level==5);
        Report->SetStringField(TEXT("input_delivery_scope"),TEXT("engine scenario created two persistent slot files, then exited; next phase runs in a fresh process"));
    } else if(Phase==TEXT("titlecontinue")) {
        const bool BeganOnTitle=P.Page==EParityPage::Title && P.TitleOption==0;
        const bool Continued=P.Confirm();
        const FParitySnapshot& S=P.State()->GetSnapshot();
        const bool HasSlotTwoItem=S.Inventory.ContainsByPredicate([](const FParityItem& Item){return Item.RefKey==TEXT("fixture:continue-slot-two");});
        const bool HasSlotOneItem=S.Inventory.ContainsByPredicate([](const FParityItem& Item){return Item.RefKey==TEXT("fixture:continue-slot-one");});
        Flag(TEXT("continue_loaded_newest_valid_slot_in_fresh_process"),BeganOnTitle && Continued &&
            P.Page==EParityPage::Play && P.LoadedSlot==2 && P.Scene->CurrentCellKey==TEXT("MuseumInspection") &&
            S.Level==5 && HasSlotTwoItem && !HasSlotOneItem);
        Report->SetNumberField(TEXT("loaded_slot"),P.LoadedSlot);
        Report->SetStringField(TEXT("loaded_cell"),P.Scene->CurrentCellKey);
        Report->SetNumberField(TEXT("loaded_level"),S.Level);
        Report->SetStringField(TEXT("input_delivery_scope"),TEXT("fresh packaged process opened Title and confirmed Continue against slot files from the prior process"));
    } else if(Phase==TEXT("titlelegacycontinue")) {
        const bool BeganOnTitle=P.Page==EParityPage::Title && P.TitleOption==0;
        const bool Continued=P.Confirm();
        const FParitySnapshot& S=P.State()->GetSnapshot();
        const bool HasLegacyApple=S.Inventory.ContainsByPredicate([](const FParityItem& Item){return Item.RefKey==TEXT("Oblivion.esm:0564EE");});
        const bool HasLegacyWitness=S.NPCs.ContainsByPredicate([](const FParityNPC& NPC){return NPC.RefKey==TEXT("fixture:witness");});
        Flag(TEXT("legacy_two_slot_continue_loaded_newest_by_file_time"),BeganOnTitle && Continued &&
            P.Page==EParityPage::Play && P.LoadedSlot==2 && P.Scene->CurrentCellKey==TEXT("Oblivion.esm:0560A4") &&
            S.Level==2 && S.SE38Stage==200 && HasLegacyApple && HasLegacyWitness);
        Report->SetNumberField(TEXT("loaded_slot"),P.LoadedSlot);
        Report->SetStringField(TEXT("loaded_cell"),P.Scene->CurrentCellKey);
        Report->SetNumberField(TEXT("loaded_level"),S.Level);
        Report->SetStringField(TEXT("input_delivery_scope"),TEXT("fresh candidate process loaded pre-existing FormatVersion 1 saves written before SavedAtUtcTicks; ordering used filesystem timestamps"));
    } else if(Phase==TEXT("titleempty")) {
        UParityState* S=P.State();
        const FParitySnapshot Before=S->GetSnapshot();
        const FString BeforeCell=P.Scene->CurrentCellKey;
        const FVector BeforeLocation=P.GetActorLocation();
        P.OpenPage(EParityPage::Title);
        const bool ContinueRejected=!P.Confirm();
        Flag(TEXT("continue_with_no_slots_stays_on_title"),ContinueRejected && P.Page==EParityPage::Title && P.LoadedSlot==0 &&
            !S->SlotExists(1) && !S->SlotExists(2) && S->GetSnapshot().PlayerCell==Before.PlayerCell &&
            P.Scene->CurrentCellKey==BeforeCell && P.GetActorLocation().Equals(BeforeLocation));
        P.Journal();
        P.Menu();
        const bool TitleShortcutsBlocked=P.Page==EParityPage::Title && !P.Use();
        Flag(TEXT("title_gameplay_shortcuts_cannot_open_world"),TitleShortcutsBlocked);
        const bool LoadOpened=P.SelectTitleOption(3) && P.Confirm() && P.Page==EParityPage::TitleLoad;
        P.SelectSlot(1);
        const bool EmptyRejected=!P.Confirm();
        Flag(TEXT("title_empty_slot_cannot_be_confirmed"),LoadOpened && EmptyRejected && P.Page==EParityPage::TitleLoad &&
            P.SelectedSlot==1 && P.LoadedSlot==0 && S->GetSnapshot().PlayerCell==Before.PlayerCell && P.Scene->CurrentCellKey==BeforeCell);
        Report->SetStringField(TEXT("input_delivery_scope"),TEXT("empty-user-dir state check called Title and guarded player methods; no physical key delivery claim"));
    } else if(Phase==TEXT("titlecorruptcontinue")) {
        UParityState* S=P.State();
        const FString CorruptPath=FPaths::ProjectSavedDir()/TEXT("SaveGames/OblivionParitySlot2.sav");
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(CorruptPath),true);
        const bool CorruptWritten=FFileHelper::SaveStringToFile(TEXT("not a valid Unreal save game"),*CorruptPath);
        P.OpenPage(EParityPage::Title);
        const bool Continued=P.Confirm();
        const FParitySnapshot ContinuedSnapshot=S->GetSnapshot();
        const bool FallbackToSlotOne=Continued && P.Page==EParityPage::Play && P.LoadedSlot==1 &&
            P.Scene->CurrentCellKey==TEXT("0002C1C1") && S->GetSnapshot().Level==2 &&
            S->GetSnapshot().Inventory.ContainsByPredicate([](const FParityItem& Item){return Item.RefKey==TEXT("fixture:continue-slot-one");});
        Flag(TEXT("corrupt_newest_file_did_not_block_older_valid_continue"),CorruptWritten && S->SlotExists(2) && FallbackToSlotOne);
        P.OpenPage(EParityPage::Title); P.SelectTitleOption(3); P.Confirm(); P.SelectSlot(2); P.Confirm();
        const bool CorruptDialog=P.Page==EParityPage::TitleLoadConfirm && P.SelectedSlot==2;
        P.SelectLoadConfirmationChoice(1);
        const bool CorruptRejected=!P.Confirm();
        Flag(TEXT("title_load_corrupt_slot_rejected_without_state_change"),CorruptDialog && CorruptRejected &&
            P.Page==EParityPage::TitleLoad && P.LoadedSlot==1 && P.SelectedSlot==2 &&
            S->GetSnapshot().PlayerCell==ContinuedSnapshot.PlayerCell && S->GetSnapshot().Level==ContinuedSnapshot.Level &&
            S->GetSnapshot().Inventory.Num()==ContinuedSnapshot.Inventory.Num() && P.Scene->CurrentCellKey==TEXT("0002C1C1"));
        Report->SetStringField(TEXT("corrupt_slot_path"),CorruptPath);
        Report->SetStringField(TEXT("input_delivery_scope"),TEXT("fresh packaged process corrupted only isolated slot 2, then tested Continue and title Load"));
    } else if(Phase==TEXT("titlemenu")) {
        UParityState* S=P.State();
        auto SameMap=[](const auto& A,const auto& B) {
            if (A.Num()!=B.Num()) return false;
            for (const auto& Entry:A) {
                const auto* Other=B.Find(Entry.Key);
                if (!Other || *Other!=Entry.Value) return false;
            }
            return true;
        };
        auto SameSnapshot=[&](const FParitySnapshot& A,const FParitySnapshot& B) {
            if (A.PlayerCell!=B.PlayerCell || !A.PlayerTransform.Equals(B.PlayerTransform) || A.Level!=B.Level ||
                A.SkillSchemaVersion!=B.SkillSchemaVersion || A.TrainingStateSchemaVersion!=B.TrainingStateSchemaVersion ||
                A.PlayerGold!=B.PlayerGold || A.TrainingLevel!=B.TrainingLevel ||
                A.TrainingLessonsUsedThisLevel!=B.TrainingLessonsUsedThisLevel ||
                A.ProgressionStateSchemaVersion!=B.ProgressionStateSchemaVersion ||
                A.LevelingExperiencePool!=B.LevelingExperiencePool || A.LegacyPendingLevelAwards!=B.LegacyPendingLevelAwards ||
                !SameMap(A.Attributes,B.Attributes) || A.bLevelUpPending!=B.bLevelUpPending || A.bRestLevelUpOpen!=B.bRestLevelUpOpen ||
                !SameMap(A.LevelUpAllocations,B.LevelUpAllocations) || A.SE38Stage!=B.SE38Stage || A.SE38Done!=B.SE38Done ||
                A.SE38Journal!=B.SE38Journal || A.bSE38Complete!=B.bSE38Complete || !SameMap(A.MuseumItems,B.MuseumItems) ||
                A.MuseumContributions!=B.MuseumContributions || A.bMuseumTarget!=B.bMuseumTarget ||
                A.SE38JournalKeys!=B.SE38JournalKeys || A.CollectedRefs!=B.CollectedRefs ||
                A.Inventory.Num()!=B.Inventory.Num() || A.NPCs.Num()!=B.NPCs.Num()) return false;
            if (A.Skills.Num()!=B.Skills.Num()) return false;
            for (int32 I=0; I<A.Skills.Num(); ++I)
                if (A.Skills[I].SkillKey!=B.Skills[I].SkillKey || A.Skills[I].Rank!=B.Skills[I].Rank) return false;
            for (int32 I=0; I<A.Inventory.Num(); ++I) {
                const FParityItem& X=A.Inventory[I]; const FParityItem& Y=B.Inventory[I];
                if (X.RefKey!=Y.RefKey || X.BaseKey!=Y.BaseKey || X.OwnerKey!=Y.OwnerKey || X.DisplayName!=Y.DisplayName) return false;
            }
            for (int32 I=0; I<A.NPCs.Num(); ++I) {
                const FParityNPC& X=A.NPCs[I]; const FParityNPC& Y=B.NPCs[I];
                if (X.RefKey!=Y.RefKey || X.Cell!=Y.Cell || !X.Transform.Equals(Y.Transform) || X.Health!=Y.Health || X.bDead!=Y.bDead) return false;
            }
            return true;
        };
        FParityItem SavedItem;
        SavedItem.RefKey=TEXT("fixture:title-load-saved-item"); SavedItem.BaseKey=TEXT("00033668"); SavedItem.DisplayName=TEXT("Saved slot one");
        FParityItem LatestItem;
        LatestItem.RefKey=TEXT("fixture:title-load-latest-item"); LatestItem.BaseKey=TEXT("00033669"); LatestItem.DisplayName=TEXT("Saved slot two");
        FParityItem UnsavedItem;
        UnsavedItem.RefKey=TEXT("fixture:title-load-unsaved-item"); UnsavedItem.BaseKey=TEXT("00000001"); UnsavedItem.DisplayName=TEXT("Unsaved Fixture");
        S->NewGame();
        const bool StartCell= P.Travel(TEXT("0002C1C1"));
        S->AddItem(SavedItem);
        TMap<FString,int32> SavedAttributes; SavedAttributes.Add(TEXT("Strength"),41);
        const bool SavedLevel=S->SetProgression(3,SavedAttributes);
        const bool SavedQuest=S->RequestSE38Stage(190);
        const bool SaveWritten=StartCell && SavedLevel && SavedQuest && S->SaveSlot(1);
        const FParitySnapshot SavedSnapshot=S->GetSnapshot();
        S->NewGame();
        const bool MutationCell=P.Travel(TEXT("MuseumInspection"));
        TMap<FString,int32> LatestAttributes; LatestAttributes.Add(TEXT("Intelligence"),67);
        const bool LatestSetup=S->SetProgression(5,LatestAttributes) && S->AddItem(LatestItem) && S->SaveSlot(2);
        const FParitySnapshot LatestSnapshot=S->GetSnapshot();

        P.OpenPage(EParityPage::Title);
        const bool TitlePage=P.Page==EParityPage::Title && P.TitleOption==0;
        P.Journal(); P.Menu();
        const bool TitleShortcutsBlocked=P.Page==EParityPage::Title && !P.Use();
        Flag(TEXT("title_gameplay_shortcuts_cannot_open_world"),TitleShortcutsBlocked);

        P.OpenPage(EParityPage::Title);
        const bool DownNew=P.MoveTitleOption(1) && P.TitleOption==1;
        const bool DownLoad=P.MoveTitleOption(1) && P.TitleOption==2;
        const bool UpNew=P.MoveTitleOption(-1) && P.TitleOption==1;
        const bool DownToLoad=P.MoveTitleOption(1) && P.TitleOption==2;
        const bool LoadMenuOpened=P.Confirm() && P.Page==EParityPage::TitleLoad;
        Flag(TEXT("title_load_reachable_by_vertical_keyboard_selection"),TitlePage && DownNew && DownLoad && UpNew && DownToLoad && LoadMenuOpened);
        Report->SetStringField(TEXT("title_load_prompt_heading"),TEXT("Load Game"));
        Flag(TEXT("title_two_distinct_slots_seeded"),SaveWritten && LatestSetup &&
            SavedSnapshot.PlayerCell==TEXT("0002C1C1") && LatestSnapshot.PlayerCell==TEXT("MuseumInspection") &&
            SavedSnapshot.Level==3 && LatestSnapshot.Level==5);
        P.SelectSlot(2);
        const bool LatestDialog=P.Confirm() && P.Page==EParityPage::TitleLoadConfirm && P.SelectedSlot==2;
        Report->SetStringField(TEXT("title_confirmation_text"),P.LoadConfirmationText());
        Report->SetNumberField(TEXT("title_confirmation_default_choice"),P.TitleLoadConfirmChoice);
        const bool YesDefault=P.TitleLoadConfirmChoice==0;
        P.Journal(); const bool ConfirmShortcutBlocked=P.Page==EParityPage::TitleLoadConfirm && !P.Use();
        const bool ExplicitNo=P.SelectLoadConfirmationChoice(2) && P.TitleLoadConfirmChoice==1;
        Flag(TEXT("title_no_choice_can_be_selected_explicitly"),LatestDialog && YesDefault && ExplicitNo);
        Report->SetNumberField(TEXT("title_explicit_no_choice"),P.TitleLoadConfirmChoice);
        const bool NoLatestAccepted=P.Confirm();
        Flag(TEXT("title_no_returns_to_same_list_slot_without_loading"),LatestDialog && YesDefault && ConfirmShortcutBlocked && ExplicitNo && NoLatestAccepted &&
            P.Page==EParityPage::TitleLoad && P.SelectedSlot==2 && P.LoadedSlot==0 && SameSnapshot(S->GetSnapshot(),LatestSnapshot));

        const bool ReopenedForCancel=P.Confirm() && P.Page==EParityPage::TitleLoadConfirm && P.TitleLoadConfirmChoice==0;
        P.Cancel();
        Flag(TEXT("title_escape_returns_to_list_candidate_only"),ReopenedForCancel && P.Page==EParityPage::TitleLoad &&
            P.SelectedSlot==2 && P.LoadedSlot==0 && SameSnapshot(S->GetSnapshot(),LatestSnapshot));
        P.SelectSlot(1);
        const bool TitleDialog=P.Confirm() && P.Page==EParityPage::TitleLoadConfirm && P.SelectedSlot==1;
        const bool YesChoice=P.SelectLoadConfirmationChoice(1) && P.TitleLoadConfirmChoice==0;
        const bool ReopenedForYes=TitleDialog && YesChoice;
        const bool TitleYes=P.Confirm();
        Flag(TEXT("title_yes_restores_selected_saved_slot"),ReopenedForYes && TitleYes && P.Page==EParityPage::Play &&
            P.LoadedSlot==1 && P.Scene->CurrentCellKey==TEXT("0002C1C1") && SameSnapshot(S->GetSnapshot(),SavedSnapshot));

        TMap<FString,int32> UnsavedAttributes; UnsavedAttributes.Add(TEXT("Strength"),55);
        const bool StateStillLoaded=P.Travel(TEXT("MuseumInspection")) && S->SetProgression(6,UnsavedAttributes) && S->AddItem(UnsavedItem);
        const FParitySnapshot WorldUnsaved=S->GetSnapshot();
        P.OpenPage(EParityPage::Load); P.SelectSlot(1);
        const bool WorldDialog=P.Confirm() && P.Page==EParityPage::LoadConfirm;
        Report->SetStringField(TEXT("world_confirmation_text"),P.LoadConfirmationText());
        P.Cancel();
        const bool WorldCancel=P.Page==EParityPage::Load;
        Flag(TEXT("world_escape_preserves_in_game_flow_and_state"),StateStillLoaded && WorldDialog && WorldCancel &&
            P.Page==EParityPage::Load && P.SelectedSlot==1 && P.LoadedSlot==1 && SameSnapshot(S->GetSnapshot(),WorldUnsaved));
        const bool WorldDialogAgain=P.Confirm() && P.Page==EParityPage::LoadConfirm;
        const bool WorldNo=P.SelectLoadConfirmationChoice(2) && P.Confirm();
        Flag(TEXT("world_no_still_returns_to_load_list_without_state_change"),WorldDialogAgain && WorldNo &&
            P.Page==EParityPage::Load && P.SelectedSlot==1 && P.LoadedSlot==1 && SameSnapshot(S->GetSnapshot(),WorldUnsaved));
        const bool WorldYesDialog=P.Confirm() && P.Page==EParityPage::LoadConfirm;
        const bool WorldYes=WorldYesDialog && P.Confirm();
        Flag(TEXT("world_yes_still_restores_selected_saved_slot"),WorldYes && P.Page==EParityPage::Play &&
            P.LoadedSlot==1 && SameSnapshot(S->GetSnapshot(),SavedSnapshot));

        P.OpenPage(EParityPage::Title); P.SelectTitleOption(3);
        const bool DefaultReturnList=P.Confirm() && P.Page==EParityPage::TitleLoad;
        P.SelectSlot(2);
        const bool DefaultReturnDialog=P.Confirm() && P.Page==EParityPage::TitleLoadConfirm &&
            P.SelectedSlot==2 && P.TitleLoadConfirmChoice==0;
        Report->SetNumberField(TEXT("title_default_yes_return_choice"),P.TitleLoadConfirmChoice);
        const bool DefaultReturnAccepted=DefaultReturnDialog && P.Confirm();
        Flag(TEXT("title_default_yes_return_loads_selected_slot"),DefaultReturnList && DefaultReturnAccepted &&
            P.Page==EParityPage::Play && P.LoadedSlot==2 && P.Scene->CurrentCellKey==TEXT("MuseumInspection") &&
            SameSnapshot(S->GetSnapshot(),LatestSnapshot));

        P.OpenPage(EParityPage::Title); P.SelectTitleOption(2);
        const bool NewGameStarted=P.Confirm();
        const FParitySnapshot NewGameState=S->GetSnapshot();
        Flag(TEXT("title_new_game_remains_available"),NewGameStarted && P.Page==EParityPage::Play && P.LoadedSlot==0 &&
            P.Scene->CurrentCellKey==TEXT("0002C1C1") && NewGameState.Level==1 && NewGameState.Inventory.IsEmpty() &&
            NewGameState.SE38Stage==0 && NewGameState.NPCs.IsEmpty());

        P.OpenPage(EParityPage::Menu);
        const bool ArrowChoiceIgnoredOnWorldMenu=!P.MoveTitleOption(1) && !P.SelectLoadConfirmationChoice(2);
        P.OpenPage(EParityPage::Save);
        const bool ArrowChoiceIgnoredOnWorldSave=!P.MoveTitleOption(1) && !P.SelectLoadConfirmationChoice(2);
        P.OpenPage(EParityPage::Load);
        const bool ArrowChoiceIgnoredOnWorldSlots=!P.MoveTitleOption(1) && !P.SelectLoadConfirmationChoice(2);
        P.OpenPage(EParityPage::LevelUp);
        const bool ArrowChoiceIgnoredOnWorldLevelUp=!P.MoveTitleOption(1) && !P.SelectLoadConfirmationChoice(2);
        Flag(TEXT("title_selection_helpers_reject_unrelated_world_pages"),ArrowChoiceIgnoredOnWorldMenu &&
            ArrowChoiceIgnoredOnWorldSave && ArrowChoiceIgnoredOnWorldSlots && ArrowChoiceIgnoredOnWorldLevelUp && P.Page==EParityPage::LevelUp);
        Flag(TEXT("title_fixture_setup_succeeded"),SaveWritten && MutationCell && LatestSetup);
        Report->SetStringField(TEXT("input_delivery_scope"),TEXT("state transition checks call the same guarded selection and confirmation methods; no physical or engine InputKey delivery claim"));
    } else if(Phase==TEXT("slotmetadataseed")) {
        UParityState* S=P.State();
        TMap<FString,int32> LighthouseAttributes; LighthouseAttributes.Add(TEXT("Strength"),41);
        S->NewGame();
        const bool LighthouseCell=P.Travel(TEXT("Atlas:Oblivion.esm:035DB0"));
        const bool LighthouseLevel=S->SetProgression(2,LighthouseAttributes);
        const bool LighthouseSaved=LighthouseCell && LighthouseLevel && S->SaveSlot(1);
        FParitySlotPreview LighthousePreview;
        const bool LighthouseRead=S->ReadSlotPreview(1,LighthousePreview);
        Report->SetNumberField(TEXT("lighthouse_candidate_level"),LighthousePreview.Level);
        Report->SetStringField(TEXT("lighthouse_candidate_key"),LighthousePreview.LocationKey);
        Report->SetStringField(TEXT("lighthouse_candidate_label"),LighthousePreview.LocationLabel);
        Report->SetStringField(TEXT("lighthouse_candidate_slot_text"),S->SlotPreviewText(1));
        Flag(TEXT("new_lighthouse_preview_written_and_read"),LighthouseSaved && LighthouseRead &&
            LighthousePreview.SchemaVersion==1 && !LighthousePreview.bDerivedFromLegacySnapshot &&
            LighthousePreview.Level==2 && LighthousePreview.LocationKey==TEXT("Atlas:Oblivion.esm:035DB0") &&
            LighthousePreview.LocationLabel==TEXT("Anvil Lighthouse") && S->GetSnapshot().Level==LighthousePreview.Level &&
            S->GetSnapshot().PlayerCell==LighthousePreview.LocationKey);

        TMap<FString,int32> UlfgarAttributes; UlfgarAttributes.Add(TEXT("Intelligence"),58);
        S->NewGame();
        const bool UlfgarCell=P.Travel(TEXT("Atlas:Oblivion.esm:0308D3"));
        const bool UlfgarLevel=S->SetProgression(4,UlfgarAttributes);
        const bool UlfgarSaved=UlfgarCell && UlfgarLevel && S->SaveSlot(2);
        FParitySlotPreview UlfgarPreview;
        const bool UlfgarRead=S->ReadSlotPreview(2,UlfgarPreview);
        Report->SetNumberField(TEXT("ulfgar_candidate_level"),UlfgarPreview.Level);
        Report->SetStringField(TEXT("ulfgar_candidate_key"),UlfgarPreview.LocationKey);
        Report->SetStringField(TEXT("ulfgar_candidate_label"),UlfgarPreview.LocationLabel);
        Report->SetStringField(TEXT("ulfgar_candidate_slot_text"),S->SlotPreviewText(2));
        Flag(TEXT("new_ulfgar_preview_written_and_read"),UlfgarSaved && UlfgarRead &&
            UlfgarPreview.SchemaVersion==1 && !UlfgarPreview.bDerivedFromLegacySnapshot &&
            UlfgarPreview.Level==4 && UlfgarPreview.LocationKey==TEXT("Atlas:Oblivion.esm:0308D3") &&
            UlfgarPreview.LocationLabel==TEXT("Ulfgar Fog-Eye's House") && S->GetSnapshot().Level==UlfgarPreview.Level &&
            S->GetSnapshot().PlayerCell==UlfgarPreview.LocationKey);
        Report->SetStringField(TEXT("scope"),TEXT("candidate-only SaveGame preview fixtures; Level 2 and Level 4 are authored test states, not retail progression"));
    } else if(Phase==TEXT("slotmetadataread")) {
        UParityState* S=P.State();
        FParitySlotPreview Lighthouse, Ulfgar;
        const bool LighthouseRead=S->ReadSlotPreview(1,Lighthouse);
        const bool UlfgarRead=S->ReadSlotPreview(2,Ulfgar);
        Report->SetNumberField(TEXT("loaded_lighthouse_level"),Lighthouse.Level);
        Report->SetStringField(TEXT("loaded_lighthouse_key"),Lighthouse.LocationKey);
        Report->SetStringField(TEXT("loaded_lighthouse_label"),Lighthouse.LocationLabel);
        Report->SetStringField(TEXT("loaded_lighthouse_slot_text"),S->SlotPreviewText(1));
        Report->SetNumberField(TEXT("loaded_ulfgar_level"),Ulfgar.Level);
        Report->SetStringField(TEXT("loaded_ulfgar_key"),Ulfgar.LocationKey);
        Report->SetStringField(TEXT("loaded_ulfgar_label"),Ulfgar.LocationLabel);
        Report->SetStringField(TEXT("loaded_ulfgar_slot_text"),S->SlotPreviewText(2));
        const bool LoadedUlfgar=S->LoadSlot(2);
        Flag(TEXT("fresh_process_readback_matches_both_candidate_snapshots"),LighthouseRead && UlfgarRead &&
            Lighthouse.SchemaVersion==1 && Ulfgar.SchemaVersion==1 &&
            Lighthouse.Level==2 && Lighthouse.LocationKey==TEXT("Atlas:Oblivion.esm:035DB0") &&
            Lighthouse.LocationLabel==TEXT("Anvil Lighthouse") &&
            Ulfgar.Level==4 && Ulfgar.LocationKey==TEXT("Atlas:Oblivion.esm:0308D3") &&
            Ulfgar.LocationLabel==TEXT("Ulfgar Fog-Eye's House") &&
            S->SlotPreviewText(1)==TEXT("Level 2 | Anvil Lighthouse") &&
            S->SlotPreviewText(2)==TEXT("Level 4 | Ulfgar Fog-Eye's House"));
        Flag(TEXT("fresh_process_load_restores_slot_two_state"),LoadedUlfgar &&
            S->GetSnapshot().Level==4 && S->GetSnapshot().PlayerCell==TEXT("Atlas:Oblivion.esm:0308D3"));
        Report->SetNumberField(TEXT("restored_level"),S->GetSnapshot().Level);
        Report->SetStringField(TEXT("restored_cell"),S->GetSnapshot().PlayerCell);
        Report->SetStringField(TEXT("scope"),TEXT("new candidate GVAS slots written in a prior process, then preview-decoded and loaded in this fresh process"));
    } else if(Phase==TEXT("slotmetadatalegacy")) {
        UParityState* S=P.State();
        FParitySlotPreview First,Second;
        const bool ReadFirst=S->ReadSlotPreview(1,First);
        const bool ReadSecond=S->ReadSlotPreview(2,Second);
        Report->SetNumberField(TEXT("old_slot_one_level"),First.Level);
        Report->SetStringField(TEXT("old_slot_one_key"),First.LocationKey);
        Report->SetStringField(TEXT("old_slot_one_label"),First.LocationLabel);
        Report->SetStringField(TEXT("old_slot_one_text"),S->SlotPreviewText(1));
        Report->SetNumberField(TEXT("old_slot_two_level"),Second.Level);
        Report->SetStringField(TEXT("old_slot_two_key"),Second.LocationKey);
        Report->SetStringField(TEXT("old_slot_two_label"),Second.LocationLabel);
        Report->SetStringField(TEXT("old_slot_two_text"),S->SlotPreviewText(2));
        const bool OldFallback=ReadFirst && ReadSecond && First.bDerivedFromLegacySnapshot &&
            Second.bDerivedFromLegacySnapshot && First.SchemaVersion==0 && Second.SchemaVersion==0 &&
            First.Level==1 && First.LocationKey==TEXT("0002C1C1") &&
            First.LocationLabel==TEXT("Adrian Decanius' House") &&
            Second.Level==2 && Second.LocationKey==TEXT("Oblivion.esm:0560A4") &&
            Second.LocationLabel==TEXT("Count's Arms") &&
            S->SlotPreviewText(1)==TEXT("Level 1 | Adrian Decanius' House") &&
            S->SlotPreviewText(2)==TEXT("Level 2 | Count's Arms");
        const bool OldLoad=S->LoadSlot(2);
        Flag(TEXT("pre_metadata_format_v1_saves_get_snapshot_fallback"),OldFallback);
        Flag(TEXT("pre_metadata_format_v1_save_still_loads"),OldLoad &&
            S->GetSnapshot().Level==2 && S->GetSnapshot().PlayerCell==TEXT("Oblivion.esm:0560A4"));
        Report->SetNumberField(TEXT("restored_level"),S->GetSnapshot().Level);
        Report->SetStringField(TEXT("restored_cell"),S->GetSnapshot().PlayerCell);
        Report->SetStringField(TEXT("scope"),TEXT("read-only copies of retained pre-preview FormatVersion 1 candidate saves; missing preview fields derive from the stored snapshot"));
    } else if(Phase==TEXT("slotmetadatafailure")) {
        UParityState* S=P.State();
        S->NewGame();
        const bool NoPositionRejected=!S->SaveSlot(2) && !S->SlotExists(2);
        TMap<FString,int32> Attributes; Attributes.Add(TEXT("Speed"),37);
        const bool Cell=P.Travel(TEXT("Atlas:Oblivion.esm:035DB0"));
        const bool Level=S->SetProgression(3,Attributes);
        const bool Seeded=Cell && Level && S->SaveSlot(1);
        const FParitySnapshot Before=S->GetSnapshot();
        const bool GoodSlotSeeded=S->SaveSlot(2);
        const FString GoodSlotPath=FPaths::ProjectSavedDir()/TEXT("SaveGames/OblivionParitySlot2.sav");
        TArray<uint8> GoodSlotBytesBefore,GoodSlotBytesAfter;
        const bool GoodSlotBytesRead=FFileHelper::LoadFileToArray(GoodSlotBytesBefore,*GoodSlotPath) && !GoodSlotBytesBefore.IsEmpty();
        const float InvalidNumber=std::numeric_limits<float>::quiet_NaN();
        S->SetPlayer(Before.PlayerCell,FTransform(FQuat::Identity,FVector(InvalidNumber,0.f,0.f),FVector::OneVector));
        const bool InvalidTransformObserved=!S->GetSnapshot().PlayerTransform.IsValid();
        const bool InvalidTransformSaveRejected=!S->SaveSlot(2);
        const bool GoodSlotBytesReadAfter=FFileHelper::LoadFileToArray(GoodSlotBytesAfter,*GoodSlotPath);
        const bool GoodSlotBytesPreserved=GoodSlotSeeded && GoodSlotBytesRead && InvalidTransformObserved &&
            InvalidTransformSaveRejected && GoodSlotBytesReadAfter && GoodSlotBytesBefore==GoodSlotBytesAfter;
        S->SetPlayer(Before.PlayerCell,Before.PlayerTransform);
        UParitySaveGame* Save=Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(TEXT("OblivionParitySlot1"),0));
        const bool Tampered=Save!=nullptr;
        if (Save)
        {
            Save->PreviewLevel=99;
            Save->PreviewLocationKey=TEXT("Atlas:Oblivion.esm:0308D3");
            UGameplayStatics::SaveGameToSlot(Save,TEXT("OblivionParitySlot1"),0);
        }
        FParitySlotPreview Invalid;
        const bool InconsistentRejected=Tampered && !S->ReadSlotPreview(1,Invalid);
        const FString UnavailableText=S->SlotPreviewText(1);
        const bool CoreStillLoads=S->LoadSlot(1);
        const bool StateRestored=CoreStillLoads && S->GetSnapshot().Level==Before.Level &&
            S->GetSnapshot().PlayerCell==Before.PlayerCell;

        Save=Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(TEXT("OblivionParitySlot1"),0));
        if (Save) { Save->PreviewSchemaVersion=77; UGameplayStatics::SaveGameToSlot(Save,TEXT("OblivionParitySlot1"),0); }
        FParitySlotPreview Unknown;
        const bool UnknownVersionRejected=Save && !S->ReadSlotPreview(1,Unknown);
        const bool UnknownVersionStillLoads=S->LoadSlot(1) && S->GetSnapshot().Level==Before.Level &&
            S->GetSnapshot().PlayerCell==Before.PlayerCell;
        if (Save)
        {
            Save->PreviewSchemaVersion=1;
            Save->PreviewLevel=Before.Level;
            Save->PreviewLocationKey=Before.PlayerCell;
            Save->PreviewLocationLabel.Empty();
            UGameplayStatics::SaveGameToSlot(Save,TEXT("OblivionParitySlot2"),0);
        }
        FParitySlotPreview EmptyLabel;
        const bool EmptyLabelRejected=!S->ReadSlotPreview(2,EmptyLabel) &&
            S->SlotPreviewText(2)==TEXT("Saved game | preview unavailable");
        const bool EmptyLabelStillLoads=S->LoadSlot(2) && S->GetSnapshot().Level==Before.Level &&
            S->GetSnapshot().PlayerCell==Before.PlayerCell;
        if (Save)
        {
            Save->PreviewSchemaVersion=0;
            Save->PreviewLevel=99;
            Save->PreviewLocationKey=TEXT("Atlas:Oblivion.esm:0308D3");
            Save->PreviewLocationLabel=TEXT("Anvil Lighthouse");
            UGameplayStatics::SaveGameToSlot(Save,TEXT("OblivionParitySlot2"),0);
        }
        FParitySlotPreview EmptySchemaWithPayload;
        const bool EmptySchemaPayloadRejected=!S->ReadSlotPreview(2,EmptySchemaWithPayload) &&
            S->SlotPreviewText(2)==TEXT("Saved game | preview unavailable");
        const bool EmptySchemaPayloadStillLoads=S->LoadSlot(2) && S->GetSnapshot().Level==Before.Level &&
            S->GetSnapshot().PlayerCell==Before.PlayerCell;
        Flag(TEXT("unpositioned_save_is_rejected_without_creating_file"),NoPositionRejected);
        Flag(TEXT("invalid_transform_cannot_overwrite_existing_slot_bytes"),GoodSlotBytesPreserved);
        Flag(TEXT("metadata_mismatch_hides_preview_but_preserves_loadable_gameplay_state"),Seeded && InconsistentRejected &&
            UnavailableText==TEXT("Saved game | preview unavailable") && StateRestored);
        Flag(TEXT("unknown_preview_version_fails_closed_without_blocking_core_load"),UnknownVersionRejected && UnknownVersionStillLoads);
        Flag(TEXT("schema_one_empty_label_fails_closed_without_blocking_core_load"),EmptyLabelRejected && EmptyLabelStillLoads);
        Flag(TEXT("zero_preview_version_with_unexpected_payload_fails_closed"),EmptySchemaPayloadRejected && EmptySchemaPayloadStillLoads);
        Report->SetStringField(TEXT("mismatched_preview_text"),UnavailableText);
        Report->SetNumberField(TEXT("restored_level"),S->GetSnapshot().Level);
        Report->SetStringField(TEXT("restored_cell"),S->GetSnapshot().PlayerCell);
        Report->SetStringField(TEXT("scope"),TEXT("isolated candidate save: invalid preview metadata is hidden; valid gameplay snapshot remains loadable"));
    } else if(Phase==TEXT("write")) {
        UParityState* S=P.State();
        const FString InitialCell=P.Scene->CurrentCellKey;
        const FParitySnapshot BeforeArrowTests=S->GetSnapshot();
        const FVector BeforeArrowLocation=P.GetActorLocation();
        P.OpenPage(EParityPage::Menu);
        const bool MenuArrowIgnored=!P.SelectLoadConfirmationChoice(2) && P.Page==EParityPage::Menu && P.SelectedSlot==1;
        P.OpenPage(EParityPage::Save);
        const bool SaveArrowIgnored=!P.SelectLoadConfirmationChoice(2) && P.Page==EParityPage::Save && P.SelectedSlot==1;
        P.OpenPage(EParityPage::Load);
        const bool LoadArrowIgnored=!P.SelectLoadConfirmationChoice(2) && P.Page==EParityPage::Load && P.SelectedSlot==1;
        P.OpenPage(EParityPage::LevelUp);
        const bool LevelUpArrowIgnored=!P.SelectLoadConfirmationChoice(2) && P.Page==EParityPage::LevelUp && P.SelectedSlot==1;
        Flag(TEXT("left_right_ignored_on_menu"),MenuArrowIgnored);
        Flag(TEXT("left_right_ignored_on_save_slots"),SaveArrowIgnored);
        Flag(TEXT("left_right_ignored_on_load_slots"),LoadArrowIgnored);
        Flag(TEXT("left_right_ignored_on_level_up"),LevelUpArrowIgnored);
        const FParitySnapshot AfterArrowTests=S->GetSnapshot();
        Flag(TEXT("unrelated_page_choices_leave_game_state_unchanged"),P.Scene->CurrentCellKey==InitialCell &&
            P.GetActorLocation().Equals(BeforeArrowLocation) && AfterArrowTests.SE38Stage==BeforeArrowTests.SE38Stage &&
            AfterArrowTests.Level==BeforeArrowTests.Level && AfterArrowTests.Inventory.Num()==BeforeArrowTests.Inventory.Num() &&
            AfterArrowTests.NPCs.Num()==BeforeArrowTests.NPCs.Num());
        P.OpenPage(EParityPage::Play);
        P.OpenPage(EParityPage::Load); P.SelectSlot(2);
        const bool EmptyRejected=!P.Confirm();
        Flag(TEXT("empty_slot_rejected"),EmptyRejected && P.Page==EParityPage::Load && P.LoadedSlot==0 && P.SelectedSlot==2);
        Flag(TEXT("empty_slot_state_unchanged"),P.Scene->CurrentCellKey==InitialCell && S->GetSnapshot().SE38Stage==0 && Wedges(P)==0);
        P.Cancel(); P.Cancel();
        FParityItem Starting;
        Starting.RefKey=TEXT("fixture:carried-wedge"); Starting.BaseKey=TEXT("00033668"); Starting.DisplayName=TEXT("Cheese Wedge");
        S->AddItem(Starting); Sample(TEXT("start"));
        Report->SetNumberField(TEXT("initial_count"),Wedges(P));
        Flag(TEXT("empty_slot1"),!S->SlotExists(1)); Flag(TEXT("empty_slot2"),!S->SlotExists(2));
        const FString Wedge=TEXT("0003EFE7");
        Flag(TEXT("placed_reference"),Approach(P,Wedge));
        P.GetController()->SetControlRotation(FRotator(-90,0,0));
        Report->SetStringField(TEXT("off_target_prompt"),P.Prompt());
        P.GetController()->SetControlRotation(FRotator::ZeroRotator);
        FParityTarget Hit; P.Aim(Hit);
        Report->SetStringField(TEXT("item_base_id"),Hit.BaseKey);
        Report->SetStringField(TEXT("item_ref_id"),Hit.RefKey);
        Report->SetStringField(TEXT("on_target_prompt"),P.Prompt());
        Flag(TEXT("activated"),P.Use());
        Report->SetNumberField(TEXT("post_pickup_count"),Wedges(P)); Sample(TEXT("picked"));
        S->RequestSE38Stage(200);
        Flag(TEXT("save_success"),MenuAction(P,EParityPage::Save,1)); Sample(TEXT("slot1"));
        Flag(TEXT("door_found"),Approach(P,TEXT("0002C1E6"))); Flag(TEXT("exit_door"),P.Use()); Sample(TEXT("outside"));
        Flag(TEXT("return_found"),Approach(P,TEXT("0002C3CA"))); Flag(TEXT("return_door"),P.Use()); Sample(TEXT("returned"));
        S->NewGame(); P.Travel(TEXT("0002C1C1")); S->AddItem(Starting);
        Approach(P,Wedge); Flag(TEXT("pickup_second_start"),P.Use());
        Flag(TEXT("travel_control"),P.Travel(TEXT("Oblivion.esm:0560A4")));
        Flag(TEXT("approach_apple"),Approach(P,TEXT("Oblivion.esm:0564EE")));
        Report->SetStringField(TEXT("apple_prompt"),P.Prompt()); Flag(TEXT("apple_pickup"),P.Use());
        S->RequestSE38Stage(190);
        Flag(TEXT("duplicate_stage_changed"),S->RequestSE38Stage(190));
        TMap<FString,int32> Attributes; Attributes.Add(TEXT("Strength"),45); S->SetProgression(2,Attributes);
        FParityNPC NPC; NPC.RefKey=TEXT("fixture:witness"); NPC.Cell=P.Scene->CurrentCellKey; NPC.bDead=true; NPC.Health=0; S->SetNPC(NPC);
        Flag(TEXT("save2_success"),MenuAction(P,EParityPage::Save,2)); Sample(TEXT("slot2"));
        P.OpenPage(EParityPage::Load); P.SelectSlot(1);
        const FParitySnapshot BeforeLoadAttempt=S->GetSnapshot();
        const bool DialogOpened=P.Confirm();
        Flag(TEXT("load_confirmation_opened"),DialogOpened && P.Page==EParityPage::LoadConfirm && P.LoadConfirmChoice==0 && P.LoadedSlot==2);
        Sample(TEXT("load_confirmation_yes_default"));
        P.SelectLoadConfirmationChoice(2);
        const bool NoSelected=P.LoadConfirmChoice==1;
        const bool NoAccepted=P.Confirm();
        Flag(TEXT("load_no_keeps_current_state"),NoSelected && NoAccepted && P.Page==EParityPage::Load && P.SelectedSlot==1 && P.LoadedSlot==2 &&
            P.Scene->CurrentCellKey==BeforeLoadAttempt.PlayerCell && S->GetSnapshot().SE38Stage==BeforeLoadAttempt.SE38Stage &&
            S->GetSnapshot().Inventory.Num()==BeforeLoadAttempt.Inventory.Num() && S->GetSnapshot().NPCs.Num()==BeforeLoadAttempt.NPCs.Num());
        Sample(TEXT("load_no"));
        P.SelectSlot(1); P.Confirm(); P.Cancel();
        Flag(TEXT("load_escape_returns_to_list"),P.Page==EParityPage::Load && P.SelectedSlot==1 && P.LoadedSlot==2);
        Sample(TEXT("cancelled"));
        P.SelectSlot(1); const bool ConfirmOpened=P.Confirm(); const bool LoadConfirmed=ConfirmOpened && P.Confirm();
        Flag(TEXT("load_yes_restores_slot1"),LoadConfirmed && P.Page==EParityPage::Play && P.LoadedSlot==1 &&
            P.Scene->CurrentCellKey==TEXT("0002C1C1") && S->GetSnapshot().SE38Stage==200 && Wedges(P)==2);
        Sample(TEXT("load_confirmed"));
    } else if(Phase==TEXT("atlasownership")) {
        P.State()->NewGame();
        const TMap<FString,FString> ExpectedActions={
            {TEXT("Oblivion.esm:035DB0"),TEXT("Steal")},{TEXT("Oblivion.esm:0308D3"),TEXT("Steal")},
            {TEXT("Oblivion.esm:003AAF"),TEXT("Steal")},{TEXT("Oblivion.esm:0302ED"),TEXT("Steal")},
            {TEXT("Oblivion.esm:0008C1"),TEXT("Take")},{TEXT("Oblivion.esm:0308BE"),TEXT("Take")},
            {TEXT("Oblivion.esm:093CE0"),TEXT("Steal")},{TEXT("Oblivion.esm:00C1F3"),TEXT("Take")}};
        FString ManifestText; TSharedPtr<FJsonObject> Manifest;
        const bool ManifestLoaded=FFileHelper::LoadFileToString(ManifestText,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/placed-items.json"))) &&
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText),Manifest) && Manifest.IsValid();
        JValues Rows; int32 CellsChecked=0; bool AllMatched=ManifestLoaded;
        if(ManifestLoaded) for(const auto& CellValue:Manifest->GetArrayField(TEXT("cells"))) {
            const auto Cell=CellValue->AsObject(); const FString CellKey=Cell->GetStringField(TEXT("cell"));
            const FString* Expected=ExpectedActions.Find(CellKey); if(!Expected) { AllMatched=false; continue; }
            const bool Loaded=P.Travel(TEXT("Atlas:")+CellKey); const TArray<FParityTarget> Targets=P.Scene->GetTargets();
            bool Matched=Loaded; int32 ItemsChecked=0;
            for(const auto& ItemValue:Cell->GetArrayField(TEXT("items"))) {
                const auto Item=ItemValue->AsObject(); const FString Ref=Item->GetStringField(TEXT("ref"));
                const FParityTarget* Target=Targets.FindByPredicate([&](const FParityTarget& T){return T.RefKey==Ref;});
                Matched=Matched && Target && Target->PromptAction==*Expected; ++ItemsChecked;
            }
            auto Row=MakeShared<FJsonObject>(); Row->SetStringField(TEXT("cell"),CellKey);Row->SetStringField(TEXT("expected_action"),*Expected);
            Row->SetNumberField(TEXT("item_count"),ItemsChecked);Row->SetBoolField(TEXT("native_targets_match"),Matched);
            Rows.Add(MakeShared<FJsonValueObject>(Row));AllMatched=AllMatched && Matched;++CellsChecked;
        }
        Report->SetArrayField(TEXT("cells"),Rows);
        Flag(TEXT("eight_manifest_cells_preserve_native_actions"),AllMatched && CellsChecked==8);
        Report->SetStringField(TEXT("scope"),TEXT("Candidate native manifest loading only. Atlas cell selection is harness setup; no stock action or world walking is claimed."));
    } else if(Phase==TEXT("bloatedfloatwrite")) {
        Flag(TEXT("ownership_partial_blank_metadata_remains_legacy"),
            !ParityOwnership::CanResolveManifestOwnership(false,false,true,false,"","","","") &&
            !ParityOwnership::CanResolveManifestOwnership(true,false,false,false,"","","","") &&
            !ParityOwnership::CanResolveManifestOwnership(false,true,false,false,"","","","") &&
            !ParityOwnership::CanResolveManifestOwnership(true,true,true,true,"","NPC_","","NPC_"));
        const auto UnknownReferenceOwner=ParityOwnership::Resolve("Oblivion.esm:000889","","","");
        Flag(TEXT("ownership_partial_reference_owner_identity_retained"),
            ParityOwnership::CanResolveManifestOwnership(true,false,false,false,"Oblivion.esm:000889","","","") &&
            UnknownReferenceOwner.EffectiveOwner=="Oblivion.esm:000889" && UnknownReferenceOwner.PromptAction==ParityOwnership::Prompt::Unresolved);
        Flag(TEXT("ownership_complete_surveyed_unowned_resolves"),
            ParityOwnership::CanResolveManifestOwnership(true,true,true,true,"","","","") &&
            ParityOwnership::Resolve("","","","").PromptAction==ParityOwnership::Prompt::Take);
        Flag(TEXT("ownership_legacy_owner_only_remains_legacy"),
            !ParityOwnership::CanResolveManifestOwnership(false,false,true,false,"","","Oblivion.esm:00A27B",""));

        Report->SetStringField(TEXT("scope"),TEXT("isolated Shipping candidate; actual AParityPlayer aim/use and reciprocal Atlas door activation; save then fresh-process menu restore"));
        const auto Unowned=ParityOwnership::Resolve("","","","");
        const auto PlayerOverride=ParityOwnership::Resolve("Oblivion.esm:000007","NPC_","Oblivion.esm:0897E7","NPC_");
        const auto InheritedNPC=ParityOwnership::Resolve("","","Oblivion.esm:0897E7","NPC_");
        const auto Faction=ParityOwnership::Resolve("Oblivion.esm:000888","FACT","","");
        const auto OtherOwner=ParityOwnership::Resolve("Oblivion.esm:000889","","","");
        Flag(TEXT("ownership_unowned_is_take"),Unowned.Source==ParityOwnership::OwnerSource::None && Unowned.PromptAction==ParityOwnership::Prompt::Take);
        Flag(TEXT("ownership_player_reference_overrides_cell"),PlayerOverride.Source==ParityOwnership::OwnerSource::Reference &&
            PlayerOverride.EffectiveOwner=="Oblivion.esm:000007" && PlayerOverride.PromptAction==ParityOwnership::Prompt::Unresolved);
        Flag(TEXT("ownership_cell_inherited_npc_is_steal"),InheritedNPC.Source==ParityOwnership::OwnerSource::Cell &&
            InheritedNPC.EffectiveOwner=="Oblivion.esm:0897E7" && InheritedNPC.PromptAction==ParityOwnership::Prompt::Steal);
        Flag(TEXT("ownership_faction_remains_unresolved"),Faction.Source==ParityOwnership::OwnerSource::Reference &&
            Faction.PromptAction==ParityOwnership::Prompt::Unresolved);
        Flag(TEXT("ownership_other_owner_remains_unresolved"),OtherOwner.Source==ParityOwnership::OwnerSource::Reference &&
            OtherOwner.PromptAction==ParityOwnership::Prompt::Unresolved);

        const bool ExteriorLoaded=P.Travel(TEXT("Atlas:Oblivion.esm:005F4E"));
        Flag(TEXT("exterior_atlas_cell_loaded"),ExteriorLoaded);
        Sample(TEXT("exterior"));
        if (ExteriorLoaded)
        {
            const TArray<FParityTarget> ExteriorTargets=P.Scene->GetTargets();
            const FParityTarget* OutsideDoor=ExteriorTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:0355F0");});
            Flag(TEXT("outside_door_reference_present"),OutsideDoor!=nullptr);
            if (OutsideDoor)
            {
                P.RestorePose(FTransform(FRotator::ZeroRotator,OutsideDoor->Location+FVector(-60,0,-60)));
                P.GetController()->SetControlRotation(FRotator::ZeroRotator);
                FParityTarget DoorHit; const bool DoorAimed=P.Aim(DoorHit);
                Flag(TEXT("outside_door_aimed"),DoorAimed && DoorHit.RefKey==TEXT("Oblivion.esm:0355F0") &&
                    P.Prompt()==TEXT("Open  ICWaterfrontTheBloatedFloat"));
                Report->SetStringField(TEXT("outside_door_prompt"),P.Prompt());
                const bool DoorUsed=DoorAimed && DoorHit.RefKey==TEXT("Oblivion.esm:0355F0") && P.Use();
                Flag(TEXT("reciprocal_atlas_door_used"),DoorUsed && P.LastDoorRef==TEXT("Oblivion.esm:0355F0") &&
                    P.Scene->CurrentCellKey==TEXT("Atlas:Oblivion.esm:00C1F3"));
                Report->SetStringField(TEXT("interior_cell_after_door"),P.Scene->CurrentCellKey);
                Report->SetArrayField(TEXT("interior_arrival_xyz"),Coordinates(P.GetActorLocation()));
            }
        }
        Sample(TEXT("interior"));

        const TArray<FParityTarget> InteriorTargets=P.Scene->GetTargets();
        const FParityTarget* Apple=InteriorTargets.FindByPredicate([](const FParityTarget& T){
            return T.RefKey==TEXT("Oblivion.esm:03FE91") && T.BaseKey==TEXT("Oblivion.esm:03365D");
        });
        Flag(TEXT("exact_unowned_apple_target_present"),Apple!=nullptr);
        Report->SetNumberField(TEXT("interior_target_count"),InteriorTargets.Num());
        if (Apple)
        {
            Report->SetArrayField(TEXT("apple_target_location_cm"),Coordinates(Apple->Location));
            Report->SetStringField(TEXT("apple_owner"),Apple->OwnerKey);
            Report->SetStringField(TEXT("apple_action"),Apple->Action);
            Report->SetStringField(TEXT("apple_prompt_action"),Apple->PromptAction);
            const FVector TestPose=Apple->Location+FVector(-90,0,-60);
            Flag(TEXT("apple_aim_pose_in_source_cell_bounds"),InsideExportedGeometryBounds(TEXT("Oblivion.esm:00C1F3"),TestPose) &&
                InsideExportedGeometryBounds(TEXT("Oblivion.esm:00C1F3"),TestPose+FVector(0,0,60)));
            P.RestorePose(FTransform(FRotator::ZeroRotator,TestPose));
            P.GetController()->SetControlRotation(FRotator::ZeroRotator);
            FParityTarget Hit; const bool Aimed=P.Aim(Hit);
            const FString OnPrompt=P.Prompt();
            Flag(TEXT("apple_physical_trace_hits_exact_ref"),Aimed && Hit.RefKey==TEXT("Oblivion.esm:03FE91") && Hit.BaseKey==TEXT("Oblivion.esm:03365D"));
            Flag(TEXT("apple_known_unowned_prompt_is_take"),Aimed && Hit.PromptAction==TEXT("Take") &&
                OnPrompt==TEXT("Take  Apple") && Hit.OwnerKey.IsEmpty());
            Report->SetStringField(TEXT("apple_on_prompt"),OnPrompt);
            P.GetController()->SetControlRotation(FRotator(0,180,0));
            const bool OffAim=P.Aim(Hit);
            const FString OffPrompt=P.Prompt();
            Flag(TEXT("apple_off_target_has_no_prompt"),!OffAim && OffPrompt.IsEmpty());
            Report->SetStringField(TEXT("apple_off_prompt"),OffPrompt);
            P.GetController()->SetControlRotation(FRotator::ZeroRotator);
            const FParitySnapshot Before=P.State()->GetSnapshot();
            Flag(TEXT("apple_inventory_ref_absent_before_use"),!Before.Inventory.ContainsByPredicate([](const FParityItem& I){return I.RefKey==TEXT("Oblivion.esm:03FE91");}));
            const bool Used=Aimed && Hit.RefKey==TEXT("Oblivion.esm:03FE91") && P.Use();
            const FParitySnapshot After=P.State()->GetSnapshot();
            const bool InInventory=After.Inventory.ContainsByPredicate([](const FParityItem& I){return I.RefKey==TEXT("Oblivion.esm:03FE91") &&
                I.BaseKey==TEXT("Oblivion.esm:03365D") && I.OwnerKey.IsEmpty() && I.DisplayName==TEXT("Apple");});
            const bool Collected=After.CollectedRefs.Contains(TEXT("Oblivion.esm:03FE91"));
            const bool StillPlaced=P.Scene->GetTargets().ContainsByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FE91");});
            Flag(TEXT("apple_real_use_transferred_to_inventory"),Used && InInventory);
            Flag(TEXT("apple_placed_reference_removed_after_use"),Collected && !StillPlaced);
            Sample(TEXT("after_take"));
        }
        const bool Saved=MenuAction(P,EParityPage::Save,1);
        Flag(TEXT("fresh_profile_slot_saved"),Saved && P.LoadedSlot==1);
        Sample(TEXT("saved"));
    } else if(Phase==TEXT("bloatedfloatread")) {
        Report->SetStringField(TEXT("scope"),TEXT("fresh Shipping process; menu Load confirms isolated write-process slot and restores placed-ref collection"));
        const bool Loaded=MenuAction(P,EParityPage::Load,1);
        const FParitySnapshot Restored=P.State()->GetSnapshot();
        const bool AppleInventory=Restored.Inventory.ContainsByPredicate([](const FParityItem& I){return I.RefKey==TEXT("Oblivion.esm:03FE91") &&
            I.BaseKey==TEXT("Oblivion.esm:03365D") && I.OwnerKey.IsEmpty() && I.DisplayName==TEXT("Apple");});
        const bool AppleCollected=Restored.CollectedRefs.Contains(TEXT("Oblivion.esm:03FE91"));
        const bool CorrectCell=P.Scene->CurrentCellKey==TEXT("Atlas:Oblivion.esm:00C1F3");
        const bool AppleAbsent=P.Scene->GetTargets().IndexOfByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FE91");})==INDEX_NONE;
        Flag(TEXT("menu_load_restored_slot_one"),Loaded && P.LoadedSlot==1);
        Flag(TEXT("cross_process_restore_returned_to_bloated_float"),CorrectCell);
        Flag(TEXT("cross_process_restore_kept_apple_inventory_ref"),AppleInventory);
        Flag(TEXT("cross_process_restore_kept_collected_placed_identity"),AppleCollected);
        Flag(TEXT("cross_process_restore_kept_apple_removed_from_cell"),AppleAbsent);
        Report->SetStringField(TEXT("restored_cell"),P.Scene->CurrentCellKey);
        Report->SetNumberField(TEXT("restored_inventory_count"),Restored.Inventory.Num());
        Sample(TEXT("restored"));

        const bool OwnedCell=P.Travel(TEXT("Atlas:Oblivion.esm:093CE0"));
        const TArray<FParityTarget> OwnedTargets=P.Scene->GetTargets();
        const FParityTarget* OwnedWedge=OwnedTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:08DFE0");});
        Flag(TEXT("existing_owned_wedge_cell_loaded"),OwnedCell);
        Flag(TEXT("existing_owned_wedge_prompt_stays_steal"),OwnedWedge && OwnedWedge->Action==TEXT("Take") &&
            OwnedWedge->PromptAction==TEXT("Steal") && OwnedWedge->OwnerKey==TEXT("Oblivion.esm:0897E7"));
        if (OwnedWedge)
        {
            P.RestorePose(FTransform(FRotator::ZeroRotator,OwnedWedge->Location+FVector(-90,0,-60)));
            P.GetController()->SetControlRotation(FRotator::ZeroRotator);
            FParityTarget Hit; const bool Aimed=P.Aim(Hit);
            Flag(TEXT("existing_owned_wedge_physical_trace_preserved"),Aimed && Hit.RefKey==TEXT("Oblivion.esm:08DFE0") &&
                P.Prompt()==TEXT("Steal  Cheese Wedge"));
            Flag(TEXT("existing_owned_wedge_not_transferred"),!P.State()->GetSnapshot().Inventory.ContainsByPredicate([](const FParityItem& I){return I.RefKey==TEXT("Oblivion.esm:08DFE0");}));
            Report->SetStringField(TEXT("existing_owned_wedge_prompt"),P.Prompt());
        }
    } else if(Phase==TEXT("waterfrontexteriorwrite") || Phase==TEXT("waterfrontexteriorread")) {
        const bool bWrite=Phase==TEXT("waterfrontexteriorwrite");
        const bool Loaded=MenuAction(P,EParityPage::Load,bWrite?1:2);
        const FTransform ExpectedPose=P.State()->GetSnapshot().PlayerTransform;
        bool Ready=Loaded;
        if(bWrite) Ready=Ready && Approach(P,TEXT("Oblivion.esm:03756D")) && P.Use();
        Report->SetBoolField(TEXT("prior_slot_menu_load_success"),Loaded);
        Report->SetBoolField(TEXT("returned_via_actual_door"),bWrite?Ready:true);
        auto Complete=[Report,ReportFile](bool Passed) {
            Report->SetBoolField(TEXT("passed"),Passed);
            FString Json; FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
            const bool Written=FFileHelper::SaveStringToFile(Json,*ReportFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            FPlatformMisc::RequestExitWithStatus(false,Written && Passed?0:3);
        };
        if(!Ready) { Complete(false); return; }
        AParityPlayer* Player=&P;
        FTimerHandle Settle;
        P.GetWorldTimerManager().SetTimer(Settle,FTimerDelegate::CreateWeakLambda(&P,[Player,Report,Complete,ExpectedPose,bWrite] {
            AParityPlayer& Q=*Player;
            const auto* Floor=Q.GetMovementBase();
            const bool Supported=Floor && Floor->ComponentHasTag(TEXT("ArchivedGeometry")) && !Floor->ComponentHasTag(TEXT("ParityProxy")) && Q.GetCharacterMovement()->IsMovingOnGround();
            const auto* Terrain=Q.Scene->GetTerrain();
            const bool RealExterior=Q.Scene->CurrentCellKey==TEXT("Atlas:Oblivion.esm:005F4E") && Terrain && Terrain->TileCount()>0 && Terrain->PlayerTile()==FIntPoint(5,11);
            const auto Snapshot=Q.State()->GetSnapshot();
            const bool Apple=Snapshot.CollectedRefs.Contains(TEXT("Oblivion.esm:03FE91")) && Snapshot.Inventory.ContainsByPredicate([](const FParityItem& I) {return I.RefKey==TEXT("Oblivion.esm:03FE91") && I.BaseKey==TEXT("Oblivion.esm:03365D") && I.OwnerKey.IsEmpty();});
            Report->SetStringField(TEXT("exterior_cell"),Q.Scene->CurrentCellKey);
            Report->SetBoolField(TEXT("actual_exterior_terrain_and_tile"),RealExterior);
            Report->SetBoolField(TEXT("source_mesh_support_after_settle"),Supported);
            Report->SetStringField(TEXT("source_floor_component"),Floor?Floor->GetName():TEXT(""));
            Report->SetBoolField(TEXT("collected_unowned_apple_retained"),Apple);
            Report->SetArrayField(TEXT("live_actor_xyz_cm"),Coordinates(Q.GetActorLocation()));
            bool Passed=RealExterior && Supported && Apple;
            if(bWrite) {
                const bool Saved=MenuAction(Q,EParityPage::Save,2);
                Report->SetBoolField(TEXT("exterior_slot_two_saved"),Saved && Q.LoadedSlot==2);
                Report->SetArrayField(TEXT("saved_actor_xyz_cm"),Coordinates(Q.State()->GetSnapshot().PlayerTransform.GetLocation()));
                Passed=Passed && Saved && Q.LoadedSlot==2;
            } else {
                const double Error=FVector::Dist(Q.GetActorLocation(),ExpectedPose.GetLocation());
                Report->SetNumberField(TEXT("restored_position_error_cm"),Error);
                Report->SetBoolField(TEXT("fresh_process_pose_matches_saved"),Error<=0.1 && Q.GetActorRotation().Equals(ExpectedPose.Rotator(),0.01));
                Report->SetArrayField(TEXT("expected_saved_actor_xyz_cm"),Coordinates(ExpectedPose.GetLocation()));
                Passed=Passed && Error<=0.1 && Q.GetActorRotation().Equals(ExpectedPose.Rotator(),0.01) && Q.LoadedSlot==2;
            }
            Complete(Passed);
        }),1.0f,false);
        return;
    } else if(Phase==TEXT("case13pairedhud")) {
        Report->SetStringField(TEXT("scope"),TEXT("Candidate-only stock-pose replay of the winning unowned Apple ref; no Use/Take; ordinary Player Aim and AParityHUD"));
        Report->SetStringField(TEXT("capture_mode"),TEXT("FScreenshotRequest from normal D3D11 viewport including AParityHUD on/off/on at the same converted player position"));
        const FString StartupCell=P.Scene->CurrentCellKey;
        const FString Cell=TEXT("Oblivion.esm:00C1F3");
        const bool Entered=P.Travel(TEXT("Atlas:")+Cell);
        P.OpenPage(EParityPage::Play);
        P.GetCharacterMovement()->DisableMovement();
        double StockX=-58.99,StockY=-19.52,StockZ=431.41,StockPitch=32.31,StockHeading=34.72;
        FParse::Value(FCommandLine::Get(),TEXT("ParityStockX="),StockX);
        FParse::Value(FCommandLine::Get(),TEXT("ParityStockY="),StockY);
        FParse::Value(FCommandLine::Get(),TEXT("ParityStockZ="),StockZ);
        FParse::Value(FCommandLine::Get(),TEXT("ParityHudPitch="),StockPitch);
        FParse::Value(FCommandLine::Get(),TEXT("ParityHudHeading="),StockHeading);
        const FVector Origin=FParityAtlas::CellOrigin(Cell);
        const FVector CandidateActorCenter=FVector(-84.282715,27.882812,706.380188)-Origin;
        const FRotator OnControl(-32.314999,-55.281719,0.0);
        P.RestorePose(FTransform(OnControl,CandidateActorCenter));
        UCameraComponent* Rig=P.FindComponentByClass<UCameraComponent>();
        if(Rig) { Rig->bUsePawnControlRotation=false; Rig->SetWorldLocationAndRotation(FVector(-86.069373,30.461317,784.156390)-Origin,OnControl); Rig->SetFieldOfView(78.0f); }
        Report->SetStringField(TEXT("diagnostic_camera_rig"),TEXT("Exact newly measured retail camera-manager actor on/off; returned-on directly verified CameraCachePrivate POV/FOV78. No target relocation, ordinary Aim/HUD."));
        Report->SetStringField(TEXT("startup_cell_before_travel"),StartupCell);
        Report->SetStringField(TEXT("cell_id"),P.Scene->CurrentCellKey);
        Report->SetStringField(TEXT("snapshot_cell_after_travel"),P.State()->GetSnapshot().PlayerCell);
        Report->SetBoolField(TEXT("atlas_cell_loaded"),Entered);
        Report->SetBoolField(TEXT("current_cell_after_travel_is_target"),P.Scene->CurrentCellKey==TEXT("Atlas:Oblivion.esm:00C1F3"));
        Report->SetBoolField(TEXT("snapshot_cell_after_travel_is_target"),P.State()->GetSnapshot().PlayerCell==TEXT("Atlas:Oblivion.esm:00C1F3"));
        Report->SetArrayField(TEXT("stock_player_xyz_tes"),Coordinates(FVector(StockX,StockY,StockZ)));
        Report->SetNumberField(TEXT("stock_to_candidate_scale"),1.42875);
        Report->SetArrayField(TEXT("candidate_cell_origin_cm"),Coordinates(Origin));
        Report->SetNumberField(TEXT("candidate_capsule_half_height_cm"),90.0);
        Report->SetArrayField(TEXT("candidate_actor_center_cm"),Coordinates(P.GetActorLocation()));
        Report->SetArrayField(TEXT("candidate_on_control_pitch_yaw_roll"),Coordinates(FVector(OnControl.Pitch,OnControl.Yaw,OnControl.Roll)));
        const TArray<FParityTarget> Targets=P.Scene->GetTargets();
        const FParityTarget* Apple=Targets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FE91");});
        Report->SetBoolField(TEXT("apple_target_loaded"),Apple!=nullptr);
        Report->SetStringField(TEXT("apple_target_ref"),Apple?Apple->RefKey:TEXT(""));
        Report->SetStringField(TEXT("apple_target_action"),Apple?Apple->Action:TEXT(""));
        Report->SetArrayField(TEXT("apple_target_location_cm"),Coordinates(Apple?Apple->Location:FVector::ZeroVector));
        AParityHUD* ItemHud=nullptr;
        if (APlayerController* PC=Cast<APlayerController>(P.GetController())) ItemHud=Cast<AParityHUD>(PC->GetHUD());
        Report->SetBoolField(TEXT("contextual_assets_loaded"),ItemHud && ItemHud->EnsureContextualItemAssetsLoaded());
        Report->SetBoolField(TEXT("d3d11_rhi"),GDynamicRHI && FString(GDynamicRHI->GetName())==TEXT("D3D11"));
        Report->SetStringField(TEXT("rhi"),GDynamicRHI?FString(GDynamicRHI->GetName()):TEXT(""));
        const UCameraComponent* Camera=P.FindComponentByClass<UCameraComponent>();
        if (Camera) {
            Report->SetArrayField(TEXT("candidate_camera_world_cm"),Coordinates(Camera->GetComponentLocation()));
            Report->SetNumberField(TEXT("candidate_camera_fov_degrees"),Camera->FieldOfView);
        }
        TArray<UProceduralMeshComponent*> Meshes; P.Scene->GetComponents(Meshes);
        for (UProceduralMeshComponent* Mesh:Meshes) if (Mesh && Mesh->ComponentTags.Contains(FName(TEXT("TargetRef:Oblivion.esm:03FE91")))) {
            Report->SetArrayField(TEXT("apple_visual_world_cm"),Coordinates(Mesh->GetComponentLocation()));
            Report->SetArrayField(TEXT("apple_visual_rotation_pitch_yaw_roll"),Coordinates(FVector(Mesh->GetComponentRotation().Pitch,Mesh->GetComponentRotation().Yaw,Mesh->GetComponentRotation().Roll)));
            break;
        }
        FParityTarget OnHit; const bool OnAimed=P.Aim(OnHit);
        const FString OnPrompt=P.Prompt();
        Report->SetBoolField(TEXT("on_aimed"),OnAimed && OnHit.RefKey==TEXT("Oblivion.esm:03FE91"));
        Report->SetStringField(TEXT("on_aimed_ref"),OnAimed?OnHit.RefKey:TEXT(""));
        Report->SetStringField(TEXT("on_prompt"),OnPrompt);
        Report->SetBoolField(TEXT("use_called"),false);
        Report->SetStringField(TEXT("on_frame"),FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("case13-stockpose-on.png")));
        Report->SetStringField(TEXT("off_frame"),FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("case13-stockpose-off.png")));
        Report->SetStringField(TEXT("restored_on_frame"),FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("case13-stockpose-restored-on.png")));
        if (!Entered || !Apple || !Camera) {
            FString Json; FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
            const bool Saved=FFileHelper::SaveStringToFile(Json,*ReportFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            FPlatformMisc::RequestExitWithStatus(false,Saved?3:4);
            return;
        }
        const FString OnPath=FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("case13-stockpose-on.png"));
        const FString OffPath=FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("case13-stockpose-off.png"));
        const FString RestoredOnPath=FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("case13-stockpose-restored-on.png"));
        auto SaveAndExit=[Report,ReportFile]() mutable {
            FString Json; FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
            const bool Saved=FFileHelper::SaveStringToFile(Json,*ReportFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            FPlatformMisc::RequestExitWithStatus(false,Saved?0:3);
        };
        FTimerHandle OnTimer;
        P.GetWorld()->GetTimerManager().SetTimer(OnTimer,FTimerDelegate::CreateLambda([&P,Report,OnPath,OffPath,RestoredOnPath,SaveAndExit,StockPitch,StockHeading]() mutable {
            FScreenshotRequest::RequestScreenshot(OnPath,false,false);
            FTimerHandle OffTimer;
            P.GetWorld()->GetTimerManager().SetTimer(OffTimer,FTimerDelegate::CreateLambda([&P,Report,OffPath,RestoredOnPath,SaveAndExit,StockPitch,StockHeading]() mutable {
                const FRotator OffControl(-2.845265,-55.383907,0.0);
                if(UCameraComponent* Rig=P.FindComponentByClass<UCameraComponent>()) Rig->SetWorldLocationAndRotation(FVector(-87.317844,32.279839,782.208960)-FParityAtlas::CellOrigin(TEXT("Oblivion.esm:00C1F3")),OffControl);
                P.GetController()->SetControlRotation(OffControl);
                FParityTarget OffHit; const bool OffAimed=P.Aim(OffHit); const FString OffPrompt=P.Prompt();
                Report->SetArrayField(TEXT("candidate_off_control_pitch_yaw_roll"),Coordinates(FVector(OffControl.Pitch,OffControl.Yaw,OffControl.Roll)));
                Report->SetBoolField(TEXT("off_aimed"),OffAimed && OffHit.RefKey==TEXT("Oblivion.esm:03FE91"));
                Report->SetStringField(TEXT("off_aimed_ref"),OffAimed?OffHit.RefKey:TEXT(""));
                Report->SetStringField(TEXT("off_prompt"),OffPrompt);
                FScreenshotRequest::RequestScreenshot(OffPath,false,false);
                FTimerHandle RestoreTimer;
                P.GetWorld()->GetTimerManager().SetTimer(RestoreTimer,FTimerDelegate::CreateLambda([&P,Report,RestoredOnPath,SaveAndExit,StockPitch,StockHeading]() mutable {
                    const FRotator OnControl(-29.880928,-51.963409,0.0);
                    if(UCameraComponent* Rig=P.FindComponentByClass<UCameraComponent>()) Rig->SetWorldLocationAndRotation(FVector(-86.346974,30.521469,784.035422)-FParityAtlas::CellOrigin(TEXT("Oblivion.esm:00C1F3")),OnControl);
                    P.GetController()->SetControlRotation(OnControl);
                    FParityTarget RestoredHit; const bool RestoredAimed=P.Aim(RestoredHit); const FString RestoredPrompt=P.Prompt();
                    Report->SetBoolField(TEXT("restored_on_aimed"),RestoredAimed && RestoredHit.RefKey==TEXT("Oblivion.esm:03FE91"));
                    Report->SetStringField(TEXT("restored_on_aimed_ref"),RestoredAimed?RestoredHit.RefKey:TEXT(""));
                    Report->SetStringField(TEXT("restored_on_prompt"),RestoredPrompt);
                    FScreenshotRequest::RequestScreenshot(RestoredOnPath,false,false);
                    FTimerHandle FinishTimer;
                    P.GetWorld()->GetTimerManager().SetTimer(FinishTimer,FTimerDelegate::CreateLambda([Report,OnPrompt=RestoredPrompt,SaveAndExit]() mutable {
                        Report->SetBoolField(TEXT("on_frame_written"),FPaths::FileExists(Report->GetStringField(TEXT("on_frame"))));
                        Report->SetBoolField(TEXT("off_frame_written"),FPaths::FileExists(Report->GetStringField(TEXT("off_frame"))));
                        Report->SetBoolField(TEXT("restored_on_frame_written"),FPaths::FileExists(Report->GetStringField(TEXT("restored_on_frame"))));
                        SaveAndExit();
                    }),1.0f,false);
                }),1.0f,false);
            }),1.0f,false);
        }),1.0f,false);
        return;
    } else if(Phase==TEXT("bloatedfloatvisual")) {
        Report->SetStringField(TEXT("scope"),TEXT("candidate-only normal viewport frames from exact loaded unowned Apple target; no Take"));
        Report->SetStringField(TEXT("capture_mode"),TEXT("FScreenshotRequest from normal D3D11 viewport including AParityHUD; isolated hidden desktop and -UserDir"));
        const bool Entered=P.Travel(TEXT("Atlas:Oblivion.esm:00C1F3"));
        Flag(TEXT("atlas_cell_loaded"),Entered);
        const TArray<FParityTarget> Targets=P.Scene->GetTargets();
        const FParityTarget* Apple=Targets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FE91");});
        Flag(TEXT("apple_target_loaded"),Apple!=nullptr);
        if (!Entered || !Apple)
        {
            Report->SetBoolField(TEXT("frame_on_written"),false);
            Report->SetBoolField(TEXT("frame_off_written"),false);
        }
        else
        {
            P.OpenPage(EParityPage::Play);
            P.GetCharacterMovement()->DisableMovement();
            const FVector TestPose=Apple->Location+FVector(-90,0,-60);
            P.RestorePose(FTransform(FRotator::ZeroRotator,TestPose));
            P.GetController()->SetControlRotation(FRotator::ZeroRotator);
            FParityTarget Hit; const bool Aimed=P.Aim(Hit);
            Report->SetStringField(TEXT("apple_on_prompt"),P.Prompt());
            Flag(TEXT("apple_on_target_aimed"),Aimed && Hit.RefKey==TEXT("Oblivion.esm:03FE91"));
            Report->SetBoolField(TEXT("d3d11_rhi"),GDynamicRHI && FString(GDynamicRHI->GetName())==TEXT("D3D11"));
            Report->SetStringField(TEXT("rhi"),GDynamicRHI?FString(GDynamicRHI->GetName()):TEXT(""));
            AParityHUD* ItemHud=nullptr;
            if (APlayerController* PC=Cast<APlayerController>(P.GetController())) ItemHud=Cast<AParityHUD>(PC->GetHUD());
            Report->SetBoolField(TEXT("contextual_assets_loaded"),ItemHud && ItemHud->EnsureContextualItemAssetsLoaded());
            TArray<UProceduralMeshComponent*> Meshes; P.Scene->GetComponents(Meshes);
            int32 Visuals=0,Triangles=0; bool NoCollision=false,SourceTag=false;
            for (UProceduralMeshComponent* Mesh:Meshes)
            {
                if (!Mesh || !Mesh->ComponentTags.Contains(FName(TEXT("TargetRef:Oblivion.esm:03FE91")))) continue;
                ++Visuals; NoCollision=Mesh->GetCollisionEnabled()==ECollisionEnabled::NoCollision;
                SourceTag=Mesh->ComponentTags.Contains(FName(TEXT("SourceMeshSHA256:c8c242de0d2761901d5536df9ac22650a85e07e8efb241a897df836674dd8725")));
                if (const auto* Section=Mesh->GetProcMeshSection(0)) Triangles+=Section->ProcIndexBuffer.Num()/3;
                Report->SetArrayField(TEXT("apple_visual_location_cm"),Coordinates(Mesh->GetComponentLocation()));
                Report->SetArrayField(TEXT("apple_visual_rotation_pitch_yaw_roll"),Coordinates(FVector(
                    Mesh->GetComponentRotation().Pitch,Mesh->GetComponentRotation().Yaw,Mesh->GetComponentRotation().Roll)));
                Report->SetArrayField(TEXT("apple_visual_scale"),Coordinates(Mesh->GetComponentScale()));
            }
            Report->SetNumberField(TEXT("apple_visual_components"),Visuals);
            Report->SetNumberField(TEXT("apple_visual_triangles"),Triangles);
            Report->SetBoolField(TEXT("apple_visual_no_collision"),NoCollision);
            Report->SetBoolField(TEXT("apple_source_mesh_tag"),SourceTag);
            const FString OnPath=FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("bloated-float-hud-on.png"));
            const FString OffPath=FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("bloated-float-hud-off.png"));
            Report->SetStringField(TEXT("frame_on"),OnPath); Report->SetStringField(TEXT("frame_off"),OffPath);
            auto SaveAndExit=[Report,ReportFile]() mutable {
                FString Json; FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
                const bool Saved=FFileHelper::SaveStringToFile(Json,*ReportFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                FPlatformMisc::RequestExitWithStatus(false,Saved?0:3);
            };
            FTimerHandle OnTimer;
            P.GetWorld()->GetTimerManager().SetTimer(OnTimer,FTimerDelegate::CreateLambda([&P,Report,OnPath,OffPath,SaveAndExit]() mutable {
                FScreenshotRequest::RequestScreenshot(OnPath,false,false);
                FTimerHandle OffTimer;
                P.GetWorld()->GetTimerManager().SetTimer(OffTimer,FTimerDelegate::CreateLambda([&P,Report,OnPath,OffPath,SaveAndExit]() mutable {
                    P.GetController()->SetControlRotation(FRotator(0,180,0));
                    Report->SetStringField(TEXT("apple_off_prompt"),P.Prompt());
                    FParityTarget OffTarget; const bool OffAim=P.Aim(OffTarget);
                    Report->SetBoolField(TEXT("apple_off_target_has_no_prompt"),!OffAim && P.Prompt().IsEmpty());
                    FScreenshotRequest::RequestScreenshot(OffPath,false,false);
                    FTimerHandle FinishTimer;
                    P.GetWorld()->GetTimerManager().SetTimer(FinishTimer,FTimerDelegate::CreateLambda([Report,OnPath,OffPath,SaveAndExit]() mutable {
                        Report->SetBoolField(TEXT("frame_on_written"),FPaths::FileExists(OnPath));
                        Report->SetBoolField(TEXT("frame_off_written"),FPaths::FileExists(OffPath));
                        SaveAndExit();
                    }),0.4f,false);
                }),0.4f,false);
            }),0.4f,false);
            return;
        }
    } else if(Phase==TEXT("worldownership")) {
        FString Cell,Ref; FParse::Value(FCommandLine::Get(),TEXT("ParityOwnershipCell="),Cell);
        FParse::Value(FCommandLine::Get(),TEXT("ParityOwnershipRef="),Ref);
        const bool BypassedLockedEntry=FParse::Param(FCommandLine::Get(),TEXT("ParityOwnershipBypassedLockedEntry"));
        Report->SetStringField(TEXT("setup"),TEXT("direct Atlas cell load plus actual AParityPlayer aim/use; this is not a door traversal test"));
        Report->SetBoolField(TEXT("setup_bypassed_locked_entry"),BypassedLockedEntry);
        Report->SetStringField(TEXT("requested_cell"),Cell); Report->SetStringField(TEXT("requested_ref"),Ref);
        const bool Entered=!Cell.IsEmpty() && !Ref.IsEmpty() && P.Travel(TEXT("Atlas:")+Cell);
        Flag(TEXT("entered"),Entered); Sample(TEXT("entered"));
        const TArray<FParityTarget> Targets=P.Scene->GetTargets();
        const FParityTarget* Item=Targets.FindByPredicate([&](const FParityTarget& T){return T.RefKey==Ref;});
        Flag(TEXT("target_present"),Item!=nullptr);
        if (Entered && Item)
        {
            const FVector ProposedPose=Item->Location+FVector(-90,0,-60);
            const bool FinitePose=FMath::IsFinite(ProposedPose.X) && FMath::IsFinite(ProposedPose.Y) && FMath::IsFinite(ProposedPose.Z);
            const bool InsideBounds=FinitePose && InsideExportedGeometryBounds(Cell,ProposedPose) &&
                InsideExportedGeometryBounds(Cell,ProposedPose+FVector(0,0,60));
            Flag(TEXT("pose_finite"),FinitePose); Flag(TEXT("pose_inside_exported_geometry_bounds"),InsideBounds);
            Flag(TEXT("pose_valid"),false); Flag(TEXT("aimed"),false);
            if (FinitePose && InsideBounds)
            {
                P.RestorePose(FTransform(FRotator::ZeroRotator,ProposedPose));
                const FVector ActualPose=P.GetActorLocation();
                const bool PoseValid=FMath::IsFinite(ActualPose.X) && FMath::IsFinite(ActualPose.Y) && FMath::IsFinite(ActualPose.Z) &&
                    ActualPose.Equals(ProposedPose,1.0f) && InsideExportedGeometryBounds(Cell,ActualPose);
                Report->SetArrayField(TEXT("proposed_pose"),Coordinates(ProposedPose));
                Report->SetArrayField(TEXT("actual_pose"),Coordinates(ActualPose));
                Flag(TEXT("pose_valid"),PoseValid);
                if (PoseValid)
                {
                    P.GetController()->SetControlRotation(FRotator::ZeroRotator);
                    FParityTarget Hit; const bool Seen=P.Aim(Hit);
                    Flag(TEXT("aimed"),Seen);
                    if (Seen) { Report->SetStringField(TEXT("aimed_ref"),Hit.RefKey); Report->SetStringField(TEXT("aimed_base"),Hit.BaseKey); }
                    Report->SetStringField(TEXT("prompt"),P.Prompt());
            const auto CountExactCheese=[&](){const FParitySnapshot Snapshot=P.State()->GetSnapshot(); int32 N=0; for(const FParityItem& I:Snapshot.Inventory) if(I.BaseKey==TEXT("00033668") || I.BaseKey==TEXT("Oblivion.esm:033668")) ++N; return N;};
            Report->SetNumberField(TEXT("count_before"),CountExactCheese()); Sample(TEXT("before_use"));
            const bool Used=Seen && Hit.RefKey==Ref && Hit.BaseKey==TEXT("Oblivion.esm:033668") && P.Use();
            Flag(TEXT("used_exact_wedge"),Used); Sample(TEXT("after_use"));
            const FParitySnapshot After=P.State()->GetSnapshot();
            const FParityItem* Picked=After.Inventory.FindByPredicate([&](const FParityItem& I){return I.RefKey==Ref;});
            Flag(TEXT("transferred"),Picked!=nullptr);
            if (Picked) { Report->SetStringField(TEXT("inventory_owner"),Picked->OwnerKey); Report->SetStringField(TEXT("inventory_base"),Picked->BaseKey); }
            Report->SetNumberField(TEXT("count_after"),CountExactCheese());
                }
            }
        }
    } else if(Phase==TEXT("worldwrite") || Phase==TEXT("worldread")) {
        const FString First=TEXT("Atlas:Oblivion.esm:035DB0"), Other=TEXT("Atlas:Oblivion.esm:0308D3");
        const FString A=TEXT("Oblivion.esm:009672"), B=TEXT("Oblivion.esm:009673");
        if(Phase==TEXT("worldwrite")) {
            Flag(TEXT("entered"),P.Travel(First)); Sample(TEXT("before"));
            const auto Targets=P.Scene->GetTargets();
            const FParityTarget* Item=Targets.FindByPredicate([&](const FParityTarget& T){return T.RefKey==A;});
            if(Item) {
                // Aim at the table from outside the source references' overlapping pick radii.
                P.RestorePose(FTransform(FRotator(-90,0,0),Item->Location+FVector(0,0,80)));
                FParityTarget Hit; bool Seen=P.Aim(Hit);
                Flag(TEXT("saw_item"),Seen); Report->SetStringField(TEXT("aimed_ref"),Hit.RefKey);
                Report->SetStringField(TEXT("action"),P.Prompt());
                Flag(TEXT("took_one"),Seen && (Hit.RefKey==A || Hit.RefKey==B) && P.Use());
            }
            Sample(TEXT("picked")); Flag(TEXT("left"),P.Travel(Other)); Sample(TEXT("other"));
            Flag(TEXT("returned"),P.Travel(First)); Sample(TEXT("reentered"));
            Flag(TEXT("save"),MenuAction(P,EParityPage::Save,1)); Sample(TEXT("saved"));
        } else {
            Flag(TEXT("load"),MenuAction(P,EParityPage::Load,1)); Sample(TEXT("restored"));
        }
    } else if(Phase==TEXT("shared-write")) {
        UParityState* S=P.State();
        Report->SetStringField(TEXT("interaction_basis"),TEXT("Packaged candidate normal title-load/save handlers, Atlas page travel, UCharacterMovementComponent movement input, normal Aim/Use, sourced placed references. No inventory or quest state is injected."));
        const bool LoadedB=TitleLoadSlot(P,2);
        const FParitySnapshot Starting=S->GetSnapshot();
        Report->SetObjectField(TEXT("slot2_start_snapshot"),SnapshotRecord(Starting));
        Flag(TEXT("slot2_start_live_pose_matches_snapshot"),LoadedB && AddLivePoseReadback(P,Starting,Report,TEXT("slot2_start")));
        const FParitySkill* Armorer=Starting.Skills.FindByPredicate([](const FParitySkill& X){return X.SkillKey==TEXT("armorer");});
        const bool StartingBMatches=LoadedB && Starting.Level==2 && FMath::IsNearlyEqual(Starting.LevelingExperiencePool,3101.74169921875f,0.001f) &&
            Starting.PlayerGold==3 && Starting.TrainingLessonsUsedThisLevel==0 && Armorer && Armorer->Rank==31 &&
            Starting.Inventory.IsEmpty() && Starting.SE38Stage==0 && Starting.SE38Done.IsEmpty() && Starting.SE38Journal.IsEmpty() && Starting.NPCs.IsEmpty();
        Flag(TEXT("authentic_slot2_loaded_by_title_menu"),LoadedB);
        Flag(TEXT("authentic_post_bed_start_state_matches_receipt"),StartingBMatches);
        const bool EnteredFloat=TravelAtlasViaMenu(P,TEXT("Oblivion.esm:00C1F3"));
        Report->SetStringField(TEXT("float_entry_route"),TEXT("Selected Bloated Float interior from the ordinary atlas. Spawn uses the 0355F0 arrival. The capsule follows original PGRD 01571B to the first orange."));
        const TArray<FParityTarget> BeforeItems=P.Scene->GetTargets();
        const FParityTarget* FirstItem=BeforeItems.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEA3");});
        const FParityTarget* HeldoutItem=BeforeItems.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEB4");});
        const bool SameBaseReferences=FirstItem && HeldoutItem && FirstItem->BaseKey==TEXT("Oblivion.esm:07588E") &&
            HeldoutItem->BaseKey==FirstItem->BaseKey && FirstItem->OwnerKey.IsEmpty() && HeldoutItem->OwnerKey.IsEmpty();
        Flag(TEXT("atlas_menu_entered_real_bloated_float_cell"),EnteredFloat);
        Flag(TEXT("both_independent_unowned_same_base_source_refs_present"),SameBaseReferences);
        int32 FirstWalkSteps=0; FVector FirstWalkStart=FVector::ZeroVector,FirstWalkEnd=FVector::ZeroVector; TArray<FVector> FirstRoutePositions;
        const bool FirstWalked=EnteredFloat && WalkRouteWithMovement(P,FloatOrangePath(true),FirstWalkSteps,FirstRoutePositions);
        if(!FirstRoutePositions.IsEmpty()) { FirstWalkStart=FirstRoutePositions[0]; FirstWalkEnd=FirstRoutePositions.Last(); }
        FString FirstPrompt; FParityTarget FirstHit; bool FirstAimed=false;
        const bool FirstUsed=FirstWalked && AimAndUseRef(P,TEXT("Oblivion.esm:03FEA3"),FirstPrompt,FirstHit,FirstAimed);
        FParitySnapshot AfterFirst=S->GetSnapshot();
        const FParityItem* FirstOwned=AfterFirst.Inventory.FindByPredicate([](const FParityItem& I){return I.RefKey==TEXT("Oblivion.esm:03FEA3");});
        const TArray<FParityTarget> AfterFirstTargets=P.Scene->GetTargets();
        const bool FirstRemoved=AfterFirstTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEA3");})==nullptr;
        const bool SecondStillThere=AfterFirstTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEB4");})!=nullptr;
        Report->SetNumberField(TEXT("first_orange_walk_steps"),FirstWalkSteps);
        Report->SetArrayField(TEXT("first_orange_walk_start"),Coordinates(FirstWalkStart));
        Report->SetArrayField(TEXT("first_orange_walk_end"),Coordinates(FirstWalkEnd));
        JValues FirstOrangeNodes; for(const FVector& Node:FirstRoutePositions) FirstOrangeNodes.Add(MakeShared<FJsonValueArray>(Coordinates(Node)));
        Report->SetArrayField(TEXT("first_orange_authored_path_node_positions"),FirstOrangeNodes);
        Report->SetStringField(TEXT("first_orange_path_source"),TEXT("Oblivion.esm PGRD 01571B, held-out route for ref 03FEA3 in review/shared-systems-audit/actor-source-pathgrid-02.json"));
        Report->SetStringField(TEXT("first_orange_prompt"),FirstPrompt);
        Report->SetStringField(TEXT("first_orange_aimed_ref"),FirstAimed?FirstHit.RefKey:FString());
        Report->SetStringField(TEXT("first_orange_aimed_base"),FirstAimed?FirstHit.BaseKey:FString());
        Report->SetStringField(TEXT("first_orange_inventory_owner"),FirstOwned?FirstOwned->OwnerKey:TEXT("<missing>"));
        Report->SetNumberField(TEXT("orange_stack_count_after_first_use"),AfterFirst.Inventory.FilterByPredicate([](const FParityItem& I){return I.BaseKey==TEXT("Oblivion.esm:07588E");}).Num());
        Flag(TEXT("walked_aimed_and_used_first_orange_normally"),FirstWalked && FirstAimed && FirstUsed && FirstPrompt==TEXT("Take  Orange"));
        Flag(TEXT("first_orange_ref_added_unowned_and_removed"),FirstOwned && FirstOwned->BaseKey==TEXT("Oblivion.esm:07588E") && FirstOwned->OwnerKey.IsEmpty() && FirstRemoved);
        Flag(TEXT("same_base_second_ref_remained_after_first_pickup"),SecondStillThere);
        const bool LeftFloat=TravelAtlasViaMenu(P,TEXT("Oblivion.esm:02C170"));
        const bool ReturnedFloat=LeftFloat && TravelAtlasViaMenu(P,TEXT("Oblivion.esm:00C1F3"));
        const TArray<FParityTarget> ReturnedTargets=P.Scene->GetTargets();
        const bool FirstAbsentAfterReturn=ReturnedTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEA3");})==nullptr;
        const FParityTarget* SecondAfterReturn=ReturnedTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEB4");});
        Flag(TEXT("left_and_returned_through_atlas_menu"),LeftFloat && ReturnedFloat);
        Flag(TEXT("picked_ref_stays_removed_after_return"),FirstAbsentAfterReturn);
        Flag(TEXT("held_out_same_base_ref_stays_present_after_return"),SecondAfterReturn && SecondAfterReturn->BaseKey==TEXT("Oblivion.esm:07588E") && SecondAfterReturn->OwnerKey.IsEmpty());
        const bool EnteredMuseum=TravelAtlasViaMenu(P,TEXT("Oblivion.esm:012317"));
        Report->SetStringField(TEXT("museum_access_route"),TEXT("Selected the museum interior from the ordinary atlas. The player starts at the 0451D4 arrival and follows the original PGRD 013143 toward Una."));
        const TArray<FParityTarget> MuseumTargets=P.Scene->GetTargets();
        const FParityTarget* UnaTarget=MuseumTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:01586E");});
        int32 UnaWalkSteps=0; FVector UnaWalkStart=P.GetActorLocation(),UnaWalkEnd=UnaWalkStart; TArray<FVector> UnaRoutePositions;
        const bool UnaWalked=EnteredMuseum && UnaTarget && WalkRouteWithMovement(P,MuseumUnaAuthoredPath(),UnaWalkSteps,UnaRoutePositions);
        UnaWalkEnd=P.GetActorLocation();
        FString UnaPrompt; FParityTarget UnaHit; bool UnaAimed=false;
        const bool UnaUsed=UnaWalked && AimAndUseRef(P,TEXT("Oblivion.esm:01586E"),UnaPrompt,UnaHit,UnaAimed);
        const bool UnaConversation=UnaUsed && P.Page==EParityPage::Conversation && P.ConversationSpeaker==TEXT("Una Armina");
        const FParitySnapshot AfterUna=S->GetSnapshot();
        const bool GreetingOnly=AfterUna.SE38Stage==10 && AfterUna.SE38Done.Contains(10) && !AfterUna.SE38Done.Contains(5) &&
            AfterUna.SE38Journal.Num()==1 && AfterUna.SE38Journal[0]==UParityState::MuseumJournalText(10) &&
            AfterUna.SE38JournalKeys.Num()==1 && AfterUna.SE38JournalKeys[0]==TEXT("LOC_LE_SE38_STAGE10_LOG0");
        Report->SetNumberField(TEXT("una_walk_steps"),UnaWalkSteps);
        Report->SetArrayField(TEXT("una_walk_start"),Coordinates(UnaWalkStart)); Report->SetArrayField(TEXT("una_walk_end"),Coordinates(UnaWalkEnd));
        JValues UnaNodes; for(const FVector& Node:UnaRoutePositions) UnaNodes.Add(MakeShared<FJsonValueArray>(Coordinates(Node)));
        Report->SetArrayField(TEXT("una_authored_path_node_positions"),UnaNodes);
        Report->SetStringField(TEXT("una_path_source"),TEXT("Winning Oblivion.esm PGRD 013143, route from review/shared-systems-audit/actor-source-pathgrid-01.json; movement follows the authored stair nodes through both landings."));
        Report->SetStringField(TEXT("una_prompt"),UnaPrompt);
        Flag(TEXT("entered_source_museum_cell"),EnteredMuseum && P.Scene->CurrentCellKey==TEXT("Atlas:Oblivion.esm:012317"));
        Flag(TEXT("una_sourced_target_found"),UnaTarget && UnaTarget->BaseKey==TEXT("Oblivion.esm:01559E"));
        Flag(TEXT("ordinary_una_talk_opens_named_conversation"),UnaWalked && UnaAimed && UnaConversation);
        Flag(TEXT("ordinary_greeting_sets_stage10_without_tour_stage5"),GreetingOnly);
        if(P.Page==EParityPage::Conversation) P.Cancel();
        const bool EnteredUlfgar=TravelAtlasViaMenu(P,TEXT("Oblivion.esm:0308D3"));
        const TArray<FParityTarget> UlfgarTargets=P.Scene->GetTargets();
        const FParityTarget* UlfgarTarget=UlfgarTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:00BC82");});
        int32 UlfgarWalkSteps=0; FVector UlfgarWalkStart=P.GetActorLocation(),UlfgarWalkEnd=UlfgarWalkStart; TArray<FVector> UlfgarRoutePositions;
        const bool UlfgarWalked=EnteredUlfgar && UlfgarTarget && WalkRouteWithMovement(P,UlfgarAuthoredPath(),UlfgarWalkSteps,UlfgarRoutePositions);
        UlfgarWalkEnd=P.GetActorLocation();
        FString UlfgarPrompt; FParityTarget UlfgarHit; bool UlfgarAimed=false;
        const bool UlfgarUsed=UlfgarWalked && AimAndUseRef(P,TEXT("Oblivion.esm:00BC82"),UlfgarPrompt,UlfgarHit,UlfgarAimed);
        const bool UlfgarConversation=UlfgarUsed && P.Page==EParityPage::Conversation && P.ConversationSpeaker==TEXT("Ulfgar Fog-Eye");
        const FParitySnapshot AfterUlfgar=S->GetSnapshot();
        const bool OtherActorDidNotChangeQuest=AfterUlfgar.SE38Stage==AfterUna.SE38Stage && AfterUlfgar.SE38Done==AfterUna.SE38Done &&
            AfterUlfgar.SE38Journal==AfterUna.SE38Journal && AfterUlfgar.SE38JournalKeys==AfterUna.SE38JournalKeys;
        Report->SetNumberField(TEXT("ulfgar_walk_steps"),UlfgarWalkSteps);
        Report->SetArrayField(TEXT("ulfgar_walk_start"),Coordinates(UlfgarWalkStart)); Report->SetArrayField(TEXT("ulfgar_walk_end"),Coordinates(UlfgarWalkEnd));
        JValues UlfgarNodes; for(const FVector& Node:UlfgarRoutePositions) UlfgarNodes.Add(MakeShared<FJsonValueArray>(Coordinates(Node)));
        Report->SetArrayField(TEXT("ulfgar_authored_path_node_positions"),UlfgarNodes);
        Report->SetStringField(TEXT("ulfgar_path_source"),TEXT("Winning Oblivion.esm PGRD 0308E3, route for ref 00BC82 from review/shared-systems-audit/actor-source-pathgrid-01.json."));
        Report->SetStringField(TEXT("ulfgar_prompt"),UlfgarPrompt);
        Flag(TEXT("ulfgar_source_target_and_identity_found"),EnteredUlfgar && UlfgarTarget && UlfgarTarget->BaseKey==TEXT("Oblivion.esm:00A27B"));
        Flag(TEXT("ordinary_ulfgar_talk_opens_named_conversation"),UlfgarWalked && UlfgarAimed && UlfgarConversation);
        Flag(TEXT("other_actor_talk_leaves_se38_unchanged"),OtherActorDidNotChangeQuest);
        if(P.Page==EParityPage::Conversation) P.Cancel();
        const bool SavedB=MenuAction(P,EParityPage::Save,2);
        const FParitySnapshot SavedSnapshot=S->GetSnapshot();
        const FParityNPC* SavedUlfgar=SavedSnapshot.NPCs.FindByPredicate([](const FParityNPC& N){return N.RefKey==TEXT("Oblivion.esm:00BC82");});
        const AParityPlacedActor* LiveUlfgar=P.Scene->FindPlacedActor(TEXT("Oblivion.esm:00BC82"));
        Report->SetObjectField(TEXT("slot2_saved_snapshot"),SnapshotRecord(SavedSnapshot));
        Report->SetNumberField(TEXT("slot2_saved_format_version"),1);
        Report->SetNumberField(TEXT("slot2_saved_ulfgar_health"),SavedUlfgar?SavedUlfgar->Health:-1.0);
        Report->SetStringField(TEXT("slot2_saved_ulfgar_ref"),SavedUlfgar?SavedUlfgar->RefKey:TEXT(""));
        Report->SetStringField(TEXT("slot2_saved_ulfgar_base"),SavedUlfgar?SavedUlfgar->BaseKey:TEXT(""));
        Report->SetStringField(TEXT("slot2_saved_ulfgar_cell"),SavedUlfgar?SavedUlfgar->Cell:TEXT(""));
        Report->SetNumberField(TEXT("slot2_saved_ulfgar_live_health"),LiveUlfgar?LiveUlfgar->PersistedHealth:-1.0);
        const int32 OrangeStackCount=SavedSnapshot.Inventory.FilterByPredicate([](const FParityItem& I){return I.BaseKey==TEXT("Oblivion.esm:07588E");}).Num();
        Report->SetNumberField(TEXT("slot2_saved_orange_stack_count"),OrangeStackCount);
        Flag(TEXT("slot2_saved_by_normal_save_page"),SavedB && P.LoadedSlot==2);
        Flag(TEXT("slot2_saved_only_first_orange_and_unowned"),OrangeStackCount==1 && SavedSnapshot.Inventory.ContainsByPredicate([](const FParityItem& I){return I.RefKey==TEXT("Oblivion.esm:03FEA3") && I.OwnerKey.IsEmpty();}) &&
            !SavedSnapshot.Inventory.ContainsByPredicate([](const FParityItem& I){return I.RefKey==TEXT("Oblivion.esm:03FEB4");}));
        Flag(TEXT("slot2_saved_greeting_journal_and_named_ulfgar"),SavedSnapshot.SE38Stage==10 && SavedSnapshot.SE38Done.Contains(10) && !SavedSnapshot.SE38Done.Contains(5) &&
            SavedSnapshot.SE38Journal.Num()==1 && SavedUlfgar && SavedUlfgar->BaseKey==TEXT("Oblivion.esm:00A27B") && SavedUlfgar->Health==86.f && !SavedUlfgar->bDead &&
            LiveUlfgar && LiveUlfgar->PersistedHealth==86.f && !LiveUlfgar->bDiagnosticDead);
    } else if(Phase==TEXT("shared-read")) {
        UParityState* S=P.State();
        Report->SetStringField(TEXT("interaction_basis"),TEXT("Fresh process, normal title Load confirmation for A, ordinary Atlas travel and movement/Aim/Use mutation held out in A, then normal title Load confirmation for B."));
        const bool LoadedA=TitleLoadSlot(P,1);
        const FParitySnapshot LoadedASnapshot=S->GetSnapshot();
        Report->SetObjectField(TEXT("slot1_loaded_snapshot"),SnapshotRecord(LoadedASnapshot));
        const bool SlotALivePose=LoadedA && AddLivePoseReadback(P,LoadedASnapshot,Report,TEXT("slot1"));
        JValues LiveSlotLoads;
        auto AppendLiveLoad=[&](const TCHAR* Label,const TCHAR* Slot,bool bLoaded,const FParitySnapshot& Snapshot)
        {
            const FVector Position=P.GetActorLocation();
            const FRotator ActorRotation=P.GetActorRotation();
            const FRotator ControlRotation=P.GetControlRotation();
            const bool bFinite=!Position.ContainsNaN() && FMath::IsFinite(ActorRotation.Yaw) && FMath::IsFinite(ControlRotation.Pitch) &&
                FMath::IsFinite(ControlRotation.Yaw) && FMath::IsFinite(ControlRotation.Roll);
            JObject Entry=MakeShared<FJsonObject>();
            Entry->SetStringField(TEXT("slot"),Slot); Entry->SetBoolField(TEXT("loaded"),bLoaded);
            Entry->SetBoolField(TEXT("cold_load"),true); Entry->SetStringField(TEXT("cold_load_phase"),TEXT("shared-read fresh packaged process"));
            Entry->SetStringField(TEXT("cold_load_event"),TEXT("Fresh packaged process completed the normal title Load flow for this slot before this readback."));
            Entry->SetStringField(TEXT("load_method"),TEXT("title menu Load -> selected slot -> default Yes -> Confirm"));
            Entry->SetStringField(TEXT("cell"),Snapshot.PlayerCell); Entry->SetStringField(TEXT("loaded_cell"),P.Scene->CurrentCellKey);
            Entry->SetArrayField(TEXT("player_location_cm"),Coordinates(Position));
            Entry->SetNumberField(TEXT("player_yaw_degrees"),ActorRotation.Yaw);
            JObject Control=MakeShared<FJsonObject>(); Control->SetNumberField(TEXT("pitch"),ControlRotation.Pitch); Control->SetNumberField(TEXT("yaw"),ControlRotation.Yaw); Control->SetNumberField(TEXT("roll"),ControlRotation.Roll);
            Entry->SetObjectField(TEXT("control_rotation_degrees"),Control);
            Entry->SetArrayField(TEXT("snapshot_player_location_cm"),Coordinates(Snapshot.PlayerTransform.GetLocation()));
            Entry->SetNumberField(TEXT("snapshot_player_yaw_degrees"),Snapshot.PlayerTransform.Rotator().Yaw);
            Entry->SetBoolField(TEXT("live_values_finite"),bFinite);
            Entry->SetBoolField(TEXT("live_pose_matches_snapshot"),Report->GetBoolField(FString(Label)+TEXT("_live_pose_matches_snapshot")));
            JValues NPCRows;
            for(const FParityNPC& NPC:Snapshot.NPCs)
            {
                JObject NPCRow=MakeShared<FJsonObject>();
                NPCRow->SetStringField(TEXT("ref"),NPC.RefKey); NPCRow->SetStringField(TEXT("base"),NPC.BaseKey);
                NPCRow->SetStringField(TEXT("cell"),NPC.Cell); NPCRow->SetNumberField(TEXT("health"),NPC.Health);
                NPCRow->SetBoolField(TEXT("dead"),NPC.bDead); NPCRow->SetBoolField(TEXT("loaded_snapshot_record"),true);
                const AParityPlacedActor* LiveNPC=P.Scene->FindPlacedActor(NPC.RefKey);
                NPCRow->SetBoolField(TEXT("live_world_actor_active"),LiveNPC!=nullptr);
                if(LiveNPC)
                {
                    NPCRow->SetStringField(TEXT("live_ref"),LiveNPC->RefKey); NPCRow->SetStringField(TEXT("live_base"),LiveNPC->BaseKey);
                    NPCRow->SetStringField(TEXT("live_cell"),LiveNPC->SourceCellKey); NPCRow->SetNumberField(TEXT("live_health"),LiveNPC->PersistedHealth);
                    NPCRow->SetBoolField(TEXT("live_dead"),LiveNPC->bDiagnosticDead);
                }
                NPCRows.Add(MakeShared<FJsonValueObject>(NPCRow));
            }
            Entry->SetArrayField(TEXT("live_npc_actors"),NPCRows);
            LiveSlotLoads.Add(MakeShared<FJsonValueObject>(Entry));
        };
        AppendLiveLoad(TEXT("slot1"),TEXT("A"),LoadedA,LoadedASnapshot);
        const FParitySkill* AArmorer=LoadedASnapshot.Skills.FindByPredicate([](const FParitySkill& X){return X.SkillKey==TEXT("armorer");});
        Flag(TEXT("slot1_loaded_through_title_menu"),LoadedA && P.LoadedSlot==1 && SlotALivePose);
        Flag(TEXT("slot1_is_original_paid_trainer_state"),LoadedA && LoadedASnapshot.Level==1 && FMath::IsNearlyEqual(LoadedASnapshot.LevelingExperiencePool,5101.74169921875f,0.001f) &&
            LoadedASnapshot.TrainingLessonsUsedThisLevel==1 && AArmorer && AArmorer->Rank==31 && LoadedASnapshot.SE38Stage==0 && LoadedASnapshot.Inventory.IsEmpty());
        const bool EnteredFloat=TravelAtlasViaMenu(P,TEXT("Oblivion.esm:00C1F3"));
        const TArray<FParityTarget> BeforeItems=P.Scene->GetTargets();
        const FParityTarget* FirstStillThere=BeforeItems.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEA3");});
        const FParityTarget* Heldout=BeforeItems.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEB4");});
        int32 HeldoutSteps=0; FVector HeldoutStart=FVector::ZeroVector,HeldoutEnd=FVector::ZeroVector;
        const bool HeldoutWalked=EnteredFloat && FirstStillThere && Heldout && FirstStillThere->BaseKey==Heldout->BaseKey &&
            WalkToTargetWithMovement(P,TEXT("Oblivion.esm:03FEB4"),HeldoutSteps,HeldoutStart,HeldoutEnd);
        FString HeldoutPrompt; FParityTarget HeldoutHit; bool HeldoutAimed=false;
        const bool HeldoutUsed=HeldoutWalked && AimAndUseRef(P,TEXT("Oblivion.esm:03FEB4"),HeldoutPrompt,HeldoutHit,HeldoutAimed);
        const FParitySnapshot MutatedA=S->GetSnapshot();
        const FParityItem* HeldoutOwned=MutatedA.Inventory.FindByPredicate([](const FParityItem& I){return I.RefKey==TEXT("Oblivion.esm:03FEB4");});
        const TArray<FParityTarget> AfterHeldoutTargets=P.Scene->GetTargets();
        const bool FirstRemains=AfterHeldoutTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEA3");})!=nullptr;
        const bool HeldoutRemoved=AfterHeldoutTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEB4");})==nullptr;
        Report->SetObjectField(TEXT("slot1_unsaved_heldout_mutation_snapshot"),SnapshotRecord(MutatedA));
        Report->SetNumberField(TEXT("heldout_walk_steps"),HeldoutSteps); Report->SetArrayField(TEXT("heldout_walk_start"),Coordinates(HeldoutStart)); Report->SetArrayField(TEXT("heldout_walk_end"),Coordinates(HeldoutEnd));
        Report->SetStringField(TEXT("heldout_prompt"),HeldoutPrompt);
        Report->SetNumberField(TEXT("slot1_unsaved_orange_stack_count"),MutatedA.Inventory.FilterByPredicate([](const FParityItem& I){return I.BaseKey==TEXT("Oblivion.esm:07588E");}).Num());
        Flag(TEXT("slot1_heldout_used_second_same_base_ref_normally"),HeldoutWalked && HeldoutAimed && HeldoutUsed && HeldoutPrompt==TEXT("Take  Orange"));
        Flag(TEXT("slot1_heldout_identity_owner_and_removal"),HeldoutOwned && HeldoutOwned->BaseKey==TEXT("Oblivion.esm:07588E") && HeldoutOwned->OwnerKey.IsEmpty() && HeldoutRemoved && FirstRemains);
        const bool LoadedB=TitleLoadSlot(P,2);
        const FParitySnapshot LoadedBSnapshot=S->GetSnapshot();
        Report->SetObjectField(TEXT("slot2_fresh_title_loaded_snapshot"),SnapshotRecord(LoadedBSnapshot));
        const bool SlotBLivePose=LoadedB && AddLivePoseReadback(P,LoadedBSnapshot,Report,TEXT("slot2_fresh"));
        AppendLiveLoad(TEXT("slot2_fresh"),TEXT("B"),LoadedB,LoadedBSnapshot);
        Report->SetArrayField(TEXT("live_slot_loads"),LiveSlotLoads);
        Flag(TEXT("slot2_loaded_after_unsaved_slot1_mutation"),LoadedB && P.LoadedSlot==2 && SlotBLivePose);
        const bool BHasFirst=LoadedBSnapshot.Inventory.ContainsByPredicate([](const FParityItem& I){return I.RefKey==TEXT("Oblivion.esm:03FEA3") && I.BaseKey==TEXT("Oblivion.esm:07588E") && I.OwnerKey.IsEmpty();});
        const bool BHasNoSecond=!LoadedBSnapshot.Inventory.ContainsByPredicate([](const FParityItem& I){return I.RefKey==TEXT("Oblivion.esm:03FEB4");});
        const FParityNPC* BActor=LoadedBSnapshot.NPCs.FindByPredicate([](const FParityNPC& N){return N.RefKey==TEXT("Oblivion.esm:00BC82");});
        const AParityPlacedActor* LiveActor=P.Scene->FindPlacedActor(TEXT("Oblivion.esm:00BC82"));
        const TArray<FParityTarget> LoadedBTargets=P.Scene->GetTargets();
        const FParityTarget* ActorTarget=LoadedBTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:00BC82");});
        const bool BActorIdentity=BActor && BActor->BaseKey==TEXT("Oblivion.esm:00A27B") && BActor->Cell==TEXT("Oblivion.esm:0308D3") && BActor->Health==86.f && !BActor->bDead &&
            LiveActor && LiveActor->RefKey==TEXT("Oblivion.esm:00BC82") && LiveActor->BaseKey==TEXT("Oblivion.esm:00A27B") && LiveActor->PersistedHealth==86.f && !LiveActor->bDiagnosticDead && ActorTarget;
        const bool BQuest=LoadedBSnapshot.SE38Stage==10 && LoadedBSnapshot.SE38Done.Contains(10) && !LoadedBSnapshot.SE38Done.Contains(5) &&
            LoadedBSnapshot.SE38Journal.Num()==1 && LoadedBSnapshot.SE38Journal[0]==UParityState::MuseumJournalText(10) &&
            LoadedBSnapshot.SE38JournalKeys.Num()==1 && LoadedBSnapshot.SE38JournalKeys[0]==TEXT("LOC_LE_SE38_STAGE10_LOG0");
        Flag(TEXT("slot2_restores_first_orange_and_keeps_second_uncollected"),BHasFirst && BHasNoSecond && LoadedBSnapshot.Inventory.FilterByPredicate([](const FParityItem& I){return I.BaseKey==TEXT("Oblivion.esm:07588E");}).Num()==1);
        Flag(TEXT("slot2_restores_named_ulfgar_identity_and_health"),BActorIdentity);
        Flag(TEXT("slot2_restores_exact_greeting_only_journal"),BQuest);
        if(ActorTarget && LoadedB && BQuest) {
            const FParitySnapshot BeforeOtherActorTalk=LoadedBSnapshot;
            FParityTarget LoadedUlfgarHit;
            if(P.Aim(LoadedUlfgarHit) && LoadedUlfgarHit.RefKey==TEXT("Oblivion.esm:00BC82")) P.Use();
            const FParitySnapshot AfterOtherActorTalk=S->GetSnapshot();
            const bool NoQuestMutation=AfterOtherActorTalk.SE38Stage==BeforeOtherActorTalk.SE38Stage && AfterOtherActorTalk.SE38Done==BeforeOtherActorTalk.SE38Done &&
                AfterOtherActorTalk.SE38Journal==BeforeOtherActorTalk.SE38Journal && AfterOtherActorTalk.SE38JournalKeys==BeforeOtherActorTalk.SE38JournalKeys;
            Flag(TEXT("fresh_loaded_ulfgar_use_does_not_change_quest"),P.ConversationSpeaker==TEXT("Ulfgar Fog-Eye") && NoQuestMutation);
            if(P.Page==EParityPage::Conversation) P.Cancel();
        } else Flag(TEXT("fresh_loaded_ulfgar_use_does_not_change_quest"),false);
        const bool ItemCellReturned=TravelAtlasViaMenu(P,TEXT("Oblivion.esm:00C1F3"));
        const TArray<FParityTarget> BItemTargets=P.Scene->GetTargets();
        const bool BFirstRemoved=BItemTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEA3");})==nullptr;
        const FParityTarget* BSecondPresent=BItemTargets.FindByPredicate([](const FParityTarget& T){return T.RefKey==TEXT("Oblivion.esm:03FEB4");});
        Flag(TEXT("slot2_world_ref_state_matches_saved_inventory_after_return"),ItemCellReturned && BFirstRemoved && BSecondPresent && BSecondPresent->OwnerKey.IsEmpty());
    } else if(Phase==TEXT("slotread")) {
        const bool Loaded1=MenuAction(P,EParityPage::Load,1);
        const FParitySnapshot Slot1=P.State()->GetSnapshot();
        Flag(TEXT("slot1_load_confirmed"),Loaded1);
        Flag(TEXT("slot1_restored"),Loaded1 && P.LoadedSlot==1 && P.Scene->CurrentCellKey==TEXT("0002C1C1") &&
            Slot1.Level==1 && Slot1.SE38Stage==200 && Slot1.bSE38Complete && Slot1.Inventory.Num()==2 && Slot1.NPCs.IsEmpty());
        Sample(TEXT("slot1"));
        const bool Loaded2=MenuAction(P,EParityPage::Load,2);
        const FParitySnapshot Slot2=P.State()->GetSnapshot();
        Flag(TEXT("slot2_load_confirmed"),Loaded2);
        Flag(TEXT("slot2_restored"),Loaded2 && P.LoadedSlot==2 && P.Scene->CurrentCellKey==TEXT("Oblivion.esm:0560A4") &&
            Slot2.Level==2 && Slot2.SE38Stage==200 && Slot2.bSE38Complete && Slot2.Inventory.Num()==3 &&
            Slot2.NPCs.ContainsByPredicate([](const FParityNPC& N){return N.RefKey==TEXT("fixture:witness") && N.bDead && N.Health==0;}));
        Sample(TEXT("slot2"));
    } else if(Phase==TEXT("museum") || Phase==TEXT("museumload")) {
        const FString Una=TEXT("Oblivion.esm:01586E");
        auto Activate=[&](const FString& Ref){return Approach(P,Ref) && P.Use();};
        if(Phase==TEXT("museum")) {
            Flag(TEXT("travel"),P.Travel(TEXT("MuseumInspection")));
            Flag(TEXT("start_quest"),Activate(Una));
            Flag(TEXT("donate_empty"),Activate(Una));
            Sample(TEXT("started"));
            bool AllPicked=true,AllDonated=true;
            for(int I=1; I<=12; ++I) {
                const FString Item=FString::Printf(TEXT("MuseumInspection:Oddity%02d"),I);
                AllPicked=Activate(Item) && AllPicked;
                AllDonated=Activate(Una) && AllDonated;
                if(I==11) Sample(TEXT("eleven"));
            }
            Flag(TEXT("picked_all"),AllPicked); Flag(TEXT("donated_all"),AllDonated);
            Flag(TEXT("save1"),MenuAction(P,EParityPage::Save,1)); Sample(TEXT("found"));
            P.State()->NewGame(); P.Travel(TEXT("MuseumInspection"));
            Flag(TEXT("death_event"),Activate(TEXT("MuseumInspection:DeathControl")));
            Flag(TEXT("save2"),MenuAction(P,EParityPage::Save,2)); Sample(TEXT("dead"));
        } else {
            Flag(TEXT("load1"),MenuAction(P,EParityPage::Load,1)); Sample(TEXT("found"));
            Flag(TEXT("load2"),MenuAction(P,EParityPage::Load,2)); Sample(TEXT("dead"));
        }
    } else if(Phase==TEXT("portals")) {
        FString Text; TSharedPtr<FJsonObject> Plan;
        JValues Rows;
        if(FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/route-expectations.json"))) &&
           FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Plan) && Plan.IsValid()) {
            for(const auto& V:Plan->GetArrayField(TEXT("routes"))) {
                const auto Row=V->AsObject(); const FString Ref=Row->GetStringField(TEXT("source_ref"));
                auto J=MakeShared<FJsonObject>();
                bool Entered=P.Travel(TEXT("Atlas:")+Row->GetStringField(TEXT("source_cell")));
                J->SetBoolField(TEXT("entered"),Entered); J->SetStringField(TEXT("before"),P.Scene->CurrentCellKey);
                J->SetStringField(TEXT("ref"),Ref);
                bool Found=Approach(P,Ref); FParityTarget Hit; P.Aim(Hit);
                J->SetBoolField(TEXT("found"),Found); J->SetStringField(TEXT("aimed_ref"),Hit.RefKey);
                J->SetBoolField(TEXT("used"),Found && Hit.RefKey==Ref && P.Use());
                J->SetStringField(TEXT("after"),P.Scene->CurrentCellKey);
                J->SetArrayField(TEXT("xyz"),Coordinates(P.GetActorLocation()));
                J->SetNumberField(TEXT("yaw"),P.GetControlRotation().Yaw);
                Rows.Add(MakeShared<FJsonValueObject>(J));
            }
        }
        Report->SetNumberField(TEXT("atlas_cells"),FParityAtlas::Cells().Num()); Report->SetArrayField(TEXT("portals"),Rows);
    } else if(Phase==TEXT("applevisual")) {
        UParityState* S=P.State();
        S->NewGame();
        const bool Entered=P.Travel(TEXT("Oblivion.esm:0560A4"));
        Flag(TEXT("entered_counts_arms_control"),Entered && P.Scene->CurrentCellKey==TEXT("Oblivion.esm:0560A4"));
        UTexture2D* ExpectedDiffuse=P.Scene->GetAppleDiffuseTexture();
        Report->SetBoolField(TEXT("runtime_diffuse_texture_loaded"),ExpectedDiffuse!=nullptr);
        if (ExpectedDiffuse) {
            Report->SetNumberField(TEXT("runtime_diffuse_width"),ExpectedDiffuse->GetSizeX());
            Report->SetNumberField(TEXT("runtime_diffuse_height"),ExpectedDiffuse->GetSizeY());
        }
        TArray<UProceduralMeshComponent*> Meshes; P.Scene->GetComponents(Meshes);
        const TArray<FString> AppleRefs={TEXT("Oblivion.esm:0564EE"),TEXT("Oblivion.esm:0564D0")};
        TArray<TSharedPtr<FJsonValue>> VisualRows;
        for (const FString& Ref:AppleRefs) {
            auto Row=MakeShared<FJsonObject>(); Row->SetStringField(TEXT("ref"),Ref);
            const TArray<FParityTarget> InitialTargets=P.Scene->GetTargets();
            const FParityTarget* Target=InitialTargets.FindByPredicate([&](const FParityTarget& T){return T.RefKey==Ref;});
            const bool TargetPinned=Target && Target->BaseKey==TEXT("Oblivion.esm:03365D") && Target->Action==TEXT("Take") && FMath::IsNearlyEqual(Target->Radius,25.f);
            Row->SetBoolField(TEXT("target_pinned"),TargetPinned);
            if (Target) {
                Row->SetArrayField(TEXT("target_location"),Coordinates(Target->Location));
                Row->SetNumberField(TEXT("target_radius"),Target->Radius);
                Row->SetStringField(TEXT("owner"),Target->OwnerKey);
                Row->SetStringField(TEXT("prompt_action"),Target->PromptAction);
            }
            UProceduralMeshComponent* Visual=nullptr;
            for (UProceduralMeshComponent* Candidate:Meshes) if (Candidate && Candidate->ComponentTags.Contains(FName(*(TEXT("TargetRef:")+Ref)))) { Visual=Candidate; break; }
            const FProcMeshSection* Section=Visual ? Visual->GetProcMeshSection(0) : nullptr;
            const int32 Triangles=Section ? Section->ProcIndexBuffer.Num()/3 : 0;
            Row->SetNumberField(TEXT("visual_triangles"),Triangles);
            const FVector ExpectedVertex0(-0.0030587203800678253,0.059878185391426086,0.016366183757781982);
            const FVector ExpectedNormal0(0.011768927797675133,0.866973340511322,-0.4982154369354248);
            const FVector2D ExpectedUV0(0.1446533203125,0.90576171875);
            const bool VertexConversion=Section && Section->ProcVertexBuffer.Num()==640 && Section->ProcVertexBuffer[0].Position.Equals(ExpectedVertex0,1e-6);
            const bool NormalConversion=Section && Section->ProcVertexBuffer.Num()==640 && Section->ProcVertexBuffer[0].Normal.Equals(ExpectedNormal0,1e-6);
            const bool UVConversion=Section && Section->ProcVertexBuffer.Num()==640 && Section->ProcVertexBuffer[0].UV0.Equals(ExpectedUV0,1e-6);
            const bool WindingConversion=Section && Section->ProcIndexBuffer.Num()==2748 &&
                Section->ProcIndexBuffer[0]==349 && Section->ProcIndexBuffer[1]==256 && Section->ProcIndexBuffer[2]==351;
            const FVector WorldUp=Visual ? Visual->GetComponentTransform().TransformVectorNoScale(FVector(0,0,1)) : FVector::ZeroVector;
            const bool UpVectorConversion=Visual && WorldUp.Equals(FVector::UpVector,1e-6);
            Row->SetBoolField(TEXT("inverse_exporter_vertex_pass"),VertexConversion);
            Row->SetBoolField(TEXT("inverse_exporter_normal_pass"),NormalConversion);
            Row->SetBoolField(TEXT("inverse_exporter_uv_pass"),UVConversion);
            Row->SetBoolField(TEXT("inverse_exporter_winding_pass"),WindingConversion);
            Row->SetBoolField(TEXT("source_up_maps_to_world_up"),UpVectorConversion);
            if (Section && Section->ProcVertexBuffer.Num()>0) {
                Row->SetArrayField(TEXT("runtime_vertex0_local_m"),Coordinates(Section->ProcVertexBuffer[0].Position));
                Row->SetArrayField(TEXT("runtime_normal0_local"),Coordinates(Section->ProcVertexBuffer[0].Normal));
                Row->SetArrayField(TEXT("runtime_uv0"),{MakeShared<FJsonValueNumber>(Section->ProcVertexBuffer[0].UV0.X),MakeShared<FJsonValueNumber>(Section->ProcVertexBuffer[0].UV0.Y)});
            }
            if (Section && Section->ProcIndexBuffer.Num()>=3) {
                Row->SetArrayField(TEXT("runtime_first_triangle"),{MakeShared<FJsonValueNumber>(Section->ProcIndexBuffer[0]),MakeShared<FJsonValueNumber>(Section->ProcIndexBuffer[1]),MakeShared<FJsonValueNumber>(Section->ProcIndexBuffer[2])});
            }
            Row->SetArrayField(TEXT("world_up_from_source_up"),Coordinates(WorldUp));
            const bool NoCollision=Visual && Visual->GetCollisionEnabled()==ECollisionEnabled::NoCollision;
            const bool AtTarget=Visual && Target && Visual->GetComponentLocation().Equals(Target->Location,0.01);
            const bool SourceMesh=Visual && Visual->ComponentTags.Contains(TEXT("SourceMeshSHA256:c8c242de0d2761901d5536df9ac22650a85e07e8efb241a897df836674dd8725"));
            const bool SourceDiffuse=Visual && Visual->ComponentTags.Contains(TEXT("SourceDiffuseDDS_SHA256:9de1459c5e8f08cece9183d28f97054fa6739b898ccd54856fef30281b737f30"));
            UMaterialInstanceDynamic* MID=Visual ? Cast<UMaterialInstanceDynamic>(Visual->GetMaterial(0)) : nullptr;
            UTexture* AppliedDiffuse=MID ? MID->K2_GetTextureParameterValue(TEXT("DiffuseMap")) : nullptr;
            const FString BaseMaterialPath=MID && MID->GetBaseMaterial() ? MID->GetBaseMaterial()->GetPathName() : FString();
            const bool MaterialApplied=MID && AppliedDiffuse && AppliedDiffuse==ExpectedDiffuse && BaseMaterialPath==TEXT("/Game/ParityMaterials/M_ArchiveDiffuse.M_ArchiveDiffuse");
            Row->SetBoolField(TEXT("visual_present"),Visual!=nullptr);
            Row->SetBoolField(TEXT("visual_visible"),Visual && Visual->IsVisible());
            Row->SetBoolField(TEXT("visual_no_collision"),NoCollision);
            Row->SetBoolField(TEXT("visual_at_target"),AtTarget);
            Row->SetBoolField(TEXT("source_mesh_tag"),SourceMesh);
            Row->SetBoolField(TEXT("source_diffuse_tag"),SourceDiffuse);
            Row->SetBoolField(TEXT("authored_diffuse_assigned"),MaterialApplied);
            Row->SetBoolField(TEXT("diffuse_texture_identity"),AppliedDiffuse && AppliedDiffuse==ExpectedDiffuse);
            if (AppliedDiffuse) Row->SetStringField(TEXT("applied_diffuse_path"),AppliedDiffuse->GetPathName());
            if (ExpectedDiffuse) Row->SetStringField(TEXT("expected_diffuse_path"),ExpectedDiffuse->GetPathName());
            if (Visual) Row->SetArrayField(TEXT("visual_bounds_cm"),Coordinates(Visual->Bounds.BoxExtent));
            if (MID && MID->GetBaseMaterial()) Row->SetStringField(TEXT("candidate_material_base"),MID->GetBaseMaterial()->GetPathName());
            const bool Approached=Approach(P,Ref);
            FParityTarget Hit; const bool Aimed=P.Aim(Hit) && Hit.RefKey==Ref;
            const FString Prompt=P.Prompt(); Row->SetStringField(TEXT("normal_prompt"),Prompt);
            const bool Used=Approached && Aimed && P.Use();
            const bool InInventory=S->GetSnapshot().Inventory.ContainsByPredicate([&](const FParityItem& I){return I.RefKey==Ref && I.BaseKey==TEXT("Oblivion.esm:03365D");});
            const bool Removed=P.Scene->GetTargets().FindByPredicate([&](const FParityTarget& T){return T.RefKey==Ref;})==nullptr;
            Row->SetBoolField(TEXT("normal_aim"),Aimed);
            Row->SetBoolField(TEXT("normal_use"),Used);
            Row->SetBoolField(TEXT("inventory_ref_added"),InInventory);
            Row->SetBoolField(TEXT("target_removed_after_use"),Removed);
            VisualRows.Add(MakeShared<FJsonValueObject>(Row));
        }
        Report->SetArrayField(TEXT("apple_trials"),VisualRows);
        Flag(TEXT("both_source_visuals_loaded"),ExpectedDiffuse && VisualRows.Num()==2 &&
            VisualRows[0]->AsObject()->GetBoolField(TEXT("visual_present")) && VisualRows[0]->AsObject()->GetNumberField(TEXT("visual_triangles"))==916 &&
            VisualRows[1]->AsObject()->GetBoolField(TEXT("visual_present")) && VisualRows[1]->AsObject()->GetNumberField(TEXT("visual_triangles"))==916);
        Flag(TEXT("orientation_conversion_passed"),VisualRows.Num()==2 &&
            VisualRows[0]->AsObject()->GetBoolField(TEXT("inverse_exporter_vertex_pass")) && VisualRows[0]->AsObject()->GetBoolField(TEXT("inverse_exporter_normal_pass")) &&
            VisualRows[0]->AsObject()->GetBoolField(TEXT("inverse_exporter_uv_pass")) && VisualRows[0]->AsObject()->GetBoolField(TEXT("inverse_exporter_winding_pass")) &&
            VisualRows[0]->AsObject()->GetBoolField(TEXT("source_up_maps_to_world_up")) &&
            VisualRows[1]->AsObject()->GetBoolField(TEXT("inverse_exporter_vertex_pass")) && VisualRows[1]->AsObject()->GetBoolField(TEXT("inverse_exporter_normal_pass")) &&
            VisualRows[1]->AsObject()->GetBoolField(TEXT("inverse_exporter_uv_pass")) && VisualRows[1]->AsObject()->GetBoolField(TEXT("inverse_exporter_winding_pass")) &&
            VisualRows[1]->AsObject()->GetBoolField(TEXT("source_up_maps_to_world_up")));
        Flag(TEXT("both_normal_pickups_passed"),VisualRows.Num()==2 &&
            VisualRows[0]->AsObject()->GetBoolField(TEXT("target_pinned")) && VisualRows[0]->AsObject()->GetBoolField(TEXT("visual_visible")) &&
            VisualRows[0]->AsObject()->GetBoolField(TEXT("visual_no_collision")) && VisualRows[0]->AsObject()->GetBoolField(TEXT("visual_at_target")) &&
            VisualRows[0]->AsObject()->GetBoolField(TEXT("source_mesh_tag")) && VisualRows[0]->AsObject()->GetBoolField(TEXT("source_diffuse_tag")) &&
            VisualRows[0]->AsObject()->GetBoolField(TEXT("authored_diffuse_assigned")) && VisualRows[0]->AsObject()->GetBoolField(TEXT("normal_aim")) &&
            VisualRows[0]->AsObject()->GetBoolField(TEXT("normal_use")) && VisualRows[0]->AsObject()->GetBoolField(TEXT("inventory_ref_added")) &&
            VisualRows[0]->AsObject()->GetBoolField(TEXT("target_removed_after_use")) &&
            VisualRows[1]->AsObject()->GetBoolField(TEXT("target_pinned")) && VisualRows[1]->AsObject()->GetBoolField(TEXT("visual_visible")) &&
            VisualRows[1]->AsObject()->GetBoolField(TEXT("visual_no_collision")) && VisualRows[1]->AsObject()->GetBoolField(TEXT("visual_at_target")) &&
            VisualRows[1]->AsObject()->GetBoolField(TEXT("source_mesh_tag")) && VisualRows[1]->AsObject()->GetBoolField(TEXT("source_diffuse_tag")) &&
            VisualRows[1]->AsObject()->GetBoolField(TEXT("authored_diffuse_assigned")) && VisualRows[1]->AsObject()->GetBoolField(TEXT("normal_aim")) &&
            VisualRows[1]->AsObject()->GetBoolField(TEXT("normal_use")) && VisualRows[1]->AsObject()->GetBoolField(TEXT("inventory_ref_added")) &&
            VisualRows[1]->AsObject()->GetBoolField(TEXT("target_removed_after_use")) && S->GetSnapshot().Inventory.Num()==2);
    } else if(Phase==TEXT("cheesevisual")) {
        UParityState* S=P.State();
        S->NewGame();
        const FString Ref=TEXT("0003EFE7"), Base=TEXT("00033668"), Owner=TEXT("Oblivion.esm:00016057");
        const bool Entered=P.Travel(TEXT("0002C1C1"));
        const TArray<FParityTarget> InitialTargets=P.Scene->GetTargets();
        const FParityTarget* Target=InitialTargets.FindByPredicate([&](const FParityTarget& T){return T.RefKey==Ref;});
        const bool TargetPinned=Target && Target->BaseKey==Base && Target->OwnerKey==Owner && Target->Action==TEXT("Take") &&
            Target->PromptAction==TEXT("Steal") && FMath::IsNearlyEqual(Target->Radius,25.f);
        TArray<UProceduralMeshComponent*> Meshes; P.Scene->GetComponents(Meshes);
        UProceduralMeshComponent* Visual=nullptr; int32 TaggedVisuals=0;
        for(UProceduralMeshComponent* Candidate:Meshes) if(Candidate && Candidate->ComponentTags.Contains(FName(*(TEXT("TargetRef:")+Ref)))) {
            ++TaggedVisuals; if(!Visual) Visual=Candidate;
        }
        const FProcMeshSection* Section=Visual ? Visual->GetProcMeshSection(0) : nullptr;
        const bool VertexConversion=Section && Section->ProcVertexBuffer.Num()==1320 &&
            Section->ProcVertexBuffer[0].Position.Equals(FVector(-0.03887458145618439,0.03338959068059921,0.06065765768289566),1e-6);
        const bool NormalConversion=Section && Section->ProcVertexBuffer.Num()==1320 &&
            Section->ProcVertexBuffer[0].Normal.Equals(FVector(0.27808523178100586,0.04308367520570755,0.9595897197723389),1e-6);
        const bool UVConversion=Section && Section->ProcVertexBuffer.Num()==1320 &&
            Section->ProcVertexBuffer[0].UV0.Equals(FVector2D(0.8447265625,0.87939453125),1e-6);
        const bool WindingConversion=Section && Section->ProcIndexBuffer.Num()==7356 &&
            Section->ProcIndexBuffer[0]==670 && Section->ProcIndexBuffer[1]==669 && Section->ProcIndexBuffer[2]==674;
        const bool NoCollision=Visual && Visual->GetCollisionEnabled()==ECollisionEnabled::NoCollision;
        const bool AtTarget=Visual && Target && Visual->GetComponentLocation().Equals(Target->Location,0.01);
        const float SourceYaw=FMath::RadiansToDegrees(1.100000023841858);
        const bool PlacementRotation=Visual && FMath::Abs(FMath::FindDeltaAngleDegrees(Visual->GetComponentRotation().Yaw,SourceYaw))<0.01;
        const bool PlacementScale=Visual && Visual->GetComponentScale().Equals(FVector(100),0.01);
        const bool SourceMesh=Visual && Visual->ComponentTags.Contains(TEXT("SourceMeshSHA256:498a376f6f7555a13a12d90fd54a7e9483db9e911ee452ef51105f0c1024b43e"));
        const bool SourceDiffuse=Visual && Visual->ComponentTags.Contains(TEXT("SourceDiffuseDDS_SHA256:6c2240232feb1769e470cd5050afae369bc98e877b0445100f03ff63652f8704"));
        UMaterialInstanceDynamic* MID=Visual ? Cast<UMaterialInstanceDynamic>(Visual->GetMaterial(0)) : nullptr;
        UTexture* AppliedDiffuse=MID ? MID->K2_GetTextureParameterValue(TEXT("DiffuseMap")) : nullptr;
        const UTexture2D* ExpectedDiffuse=P.Scene->GetCheeseDiffuseTexture();
        const bool MaterialApplied=MID && AppliedDiffuse && AppliedDiffuse==ExpectedDiffuse && MID->GetBaseMaterial() &&
            MID->GetBaseMaterial()->GetPathName()==TEXT("/Game/ParityMaterials/M_ArchiveDiffuse.M_ArchiveDiffuse");
        Flag(TEXT("entered_adrian"),Entered && P.Scene->CurrentCellKey==TEXT("0002C1C1"));
        Flag(TEXT("target_source_and_ownership_unchanged"),TargetPinned);
        Flag(TEXT("one_target_visual_no_duplicate_cube"),TaggedVisuals==1 && Visual && Visual->IsVisible() && NoCollision && AtTarget);
        Flag(TEXT("source_geometry_streams_loaded"),Section && Section->ProcIndexBuffer.Num()/3==2452 && VertexConversion && NormalConversion && UVConversion && WindingConversion);
        Flag(TEXT("source_transform_applied"),PlacementRotation && PlacementScale);
        Flag(TEXT("source_diffuse_applied"),SourceMesh && SourceDiffuse && MaterialApplied && ExpectedDiffuse && ExpectedDiffuse->GetSizeX()==256 && ExpectedDiffuse->GetSizeY()==512);
        const bool Approached=Approach(P,Ref); FParityTarget Hit; const bool Aimed=P.Aim(Hit) && Hit.RefKey==Ref;
        const FString Prompt=P.Prompt(); const bool Used=Approached && Aimed && P.Use();
        const bool InventoryAdded=S->GetSnapshot().Inventory.ContainsByPredicate([&](const FParityItem& I){return I.RefKey==Ref && I.BaseKey==Base && I.OwnerKey==Owner;});
        const bool Removed=P.Scene->GetTargets().FindByPredicate([&](const FParityTarget& T){return T.RefKey==Ref;})==nullptr;
        const bool SaveOK=Used && S->SaveSlot(1);
        const bool LoadOK=SaveOK && S->LoadSlotIf(1,[&](const FParitySnapshot& Snapshot){return P.Scene->CanLoadSnapshotCell(Snapshot);});
        if(LoadOK) { const FParitySnapshot Loaded=S->GetSnapshot(); P.Scene->LoadCell(Loaded.PlayerCell,false); P.RestorePose(Loaded.PlayerTransform); }
        const bool RestoredInventory=S->GetSnapshot().Inventory.ContainsByPredicate([&](const FParityItem& I){return I.RefKey==Ref && I.BaseKey==Base && I.OwnerKey==Owner;});
        const bool RemovedAfterLoad=P.Scene->GetTargets().FindByPredicate([&](const FParityTarget& T){return T.RefKey==Ref;})==nullptr;
        Report->SetStringField(TEXT("reference"),Ref); Report->SetStringField(TEXT("base"),Base); Report->SetStringField(TEXT("owner"),Owner);
        Report->SetNumberField(TEXT("visual_triangles"),Section ? Section->ProcIndexBuffer.Num()/3 : 0);
        Report->SetNumberField(TEXT("visual_component_count_for_ref"),TaggedVisuals);
        Report->SetNumberField(TEXT("visual_yaw_degrees"),Visual ? Visual->GetComponentRotation().Yaw : 0);
        Report->SetNumberField(TEXT("visual_scale"),Visual ? Visual->GetComponentScale().X : 0);
        Report->SetStringField(TEXT("visual_material_base"),MID && MID->GetBaseMaterial() ? MID->GetBaseMaterial()->GetPathName() : TEXT(""));
        Report->SetStringField(TEXT("normal_prompt_before_use"),Prompt);
        Report->SetBoolField(TEXT("normal_aim"),Aimed); Report->SetBoolField(TEXT("normal_use"),Used);
        Report->SetBoolField(TEXT("inventory_added"),InventoryAdded); Report->SetBoolField(TEXT("target_removed_after_use"),Removed);
        Report->SetBoolField(TEXT("save_success"),SaveOK); Report->SetBoolField(TEXT("load_success"),LoadOK);
        Report->SetBoolField(TEXT("inventory_restored"),RestoredInventory); Report->SetBoolField(TEXT("target_still_removed_after_load"),RemovedAfterLoad);
        Flag(TEXT("ordinary_pickup_and_reload_passed"),Approached && Aimed && Prompt==TEXT("Steal  Cheese Wedge") && Used && InventoryAdded && Removed && SaveOK && LoadOK && RestoredInventory && RemovedAfterLoad);
    } else if(Phase==TEXT("pairedhud")) {
        const bool Entered=P.Travel(TEXT("0002C1C1"));
        P.OpenPage(EParityPage::Play);
        double HudPitch=40.93,HudHeading=86.03;
        FParse::Value(FCommandLine::Get(),TEXT("ParityHudPitch="),HudPitch);
        FParse::Value(FCommandLine::Get(),TEXT("ParityHudHeading="),HudHeading);
        // Reuse Sol's verified player feet to candidate capsule conversion and unchanged camera.
        P.RestorePose(FTransform(FRotator(-HudPitch,HudHeading-90.0,0),FVector(345.0*1.42875,-432.0*1.42875,-211.28*1.42875+90.0)));
        P.GetCharacterMovement()->DisableMovement();
        auto HudReport=MakeShared<FJsonObject>();
        HudReport->SetNumberField(TEXT("schema"),1);
        HudReport->SetStringField(TEXT("phase"),Phase);
        HudReport->SetStringField(TEXT("scope"),TEXT("Sol-verified archived on-target player pose, default candidate camera and FOV; no pixel-perfect/full-case13 claim"));
        HudReport->SetBoolField(TEXT("entered"),Entered);
        const TArray<FParityTarget> WedgeTargets=P.Scene->GetTargets();
        const FParityTarget* WedgeTarget=WedgeTargets.FindByPredicate([&](const FParityTarget& T){return T.RefKey==TEXT("0003EFE7");});
        const bool HasTarget=WedgeTarget!=nullptr;
        TArray<UProceduralMeshComponent*> Meshes; P.Scene->GetComponents(Meshes);
        UProceduralMeshComponent* Visual=nullptr; int32 TaggedVisuals=0;
        for(UProceduralMeshComponent* Candidate:Meshes) if(Candidate && Candidate->ComponentTags.Contains(TEXT("TargetRef:0003EFE7"))) {
            ++TaggedVisuals; if(!Visual) Visual=Candidate;
        }
        const FProcMeshSection* Section=Visual ? Visual->GetProcMeshSection(0) : nullptr;
        HudReport->SetNumberField(TEXT("target_visual_components"),TaggedVisuals);
        HudReport->SetNumberField(TEXT("target_visual_triangles"),Section ? Section->ProcIndexBuffer.Num()/3 : 0);
        HudReport->SetBoolField(TEXT("target_visual_visible"),Visual && Visual->IsVisible());
        HudReport->SetBoolField(TEXT("target_visual_no_collision"),Visual && Visual->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
        HudReport->SetBoolField(TEXT("target_visual_at_target"),Visual && WedgeTarget && Visual->GetComponentLocation().Equals(WedgeTarget->Location,0.01));
        HudReport->SetBoolField(TEXT("source_mesh_tag"),Visual && Visual->ComponentTags.Contains(TEXT("SourceMeshSHA256:498a376f6f7555a13a12d90fd54a7e9483db9e911ee452ef51105f0c1024b43e")));
        HudReport->SetBoolField(TEXT("source_diffuse_tag"),Visual && Visual->ComponentTags.Contains(TEXT("SourceDiffuseDDS_SHA256:6c2240232feb1769e470cd5050afae369bc98e877b0445100f03ff63652f8704")));
        HudReport->SetBoolField(TEXT("source_geometry_triangles"),Section && Section->ProcIndexBuffer.Num()/3==2452);
        FParityTarget Aim; const bool Aimed=P.Aim(Aim);
        HudReport->SetStringField(TEXT("prompt"),P.Prompt()); HudReport->SetBoolField(TEXT("aimed"),Aimed);
        HudReport->SetStringField(TEXT("aimed_ref"),Aimed?Aim.RefKey:TEXT(""));
        HudReport->SetStringField(TEXT("aimed_action"),Aimed?Aim.PromptAction:TEXT(""));
        HudReport->SetStringField(TEXT("aimed_item"),Aimed?Aim.DisplayName:TEXT(""));
        HudReport->SetArrayField(TEXT("actor_world_cm"),Coordinates(P.GetActorLocation()));
        const FRotator Rot=P.GetControlRotation();
        HudReport->SetArrayField(TEXT("control_pitch_yaw_roll"),Coordinates(FVector(Rot.Pitch,Rot.Yaw,Rot.Roll)));
        if (const UCameraComponent* Camera=P.FindComponentByClass<UCameraComponent>()) {
            HudReport->SetArrayField(TEXT("camera_world_cm"),Coordinates(Camera->GetComponentLocation()));
            HudReport->SetNumberField(TEXT("camera_fov"),Camera->FieldOfView);
        }
        const FString Rhi=GDynamicRHI?FString(GDynamicRHI->GetName()):TEXT("");
        HudReport->SetStringField(TEXT("rhi"),Rhi); HudReport->SetBoolField(TEXT("d3d_rhi"),Rhi.Contains(TEXT("D3D")));
        HudReport->SetStringField(TEXT("capture_mode"),TEXT("FScreenshotRequest normal game viewport/backbuffer including AParityHUD"));
        FTimerHandle CaptureTimer;
        P.GetWorld()->GetTimerManager().SetTimer(CaptureTimer,FTimerDelegate::CreateLambda([&P,HudReport,ReportFile]{
            const FString ImagePath=FPaths::GetPath(ReportFile)/TEXT("paired-hud.png");
            HudReport->SetStringField(TEXT("capture_frame"),ImagePath);
            FScreenshotRequest::RequestScreenshot(ImagePath,false,false);
            FTimerHandle FinishTimer;
            P.GetWorld()->GetTimerManager().SetTimer(FinishTimer,FTimerDelegate::CreateLambda([HudReport,ReportFile,ImagePath]{
                const bool Captured=FPaths::FileExists(ImagePath); HudReport->SetBoolField(TEXT("frame_written"),Captured);
                FString Json; FJsonSerializer::Serialize(HudReport,TJsonWriterFactory<>::Create(&Json));
                const bool Saved=FFileHelper::SaveStringToFile(Json,*ReportFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                FPlatformMisc::RequestExitWithStatus(false,Saved&&Captured?0:3);
            }),3.0f,false);
        }),3.0f,false);
        return;
    } else if(Phase==TEXT("read")) {
        Sample(TEXT("start"));
        Flag(TEXT("load_success"),MenuAction(P,EParityPage::Load,1)); Sample(TEXT("loaded1"));
        Report->SetNumberField(TEXT("loaded_count"),Wedges(P));
        Report->SetStringField(TEXT("cell_id"),P.Scene->CurrentCellKey);
        Flag(TEXT("load2_success"),MenuAction(P,EParityPage::Load,2)); Sample(TEXT("loaded2"));
        Flag(TEXT("invalid_load"),P.State()->LoadSlot(3)); Sample(TEXT("failedLoad"));
        Flag(TEXT("reloaded_duplicate_changed"),P.State()->RequestSE38Stage(190)); Sample(TEXT("repeat"));
    }
    if (bSharedPhase) Report->SetBoolField(TEXT("passed"),bSharedChecksPassed);
    Report->SetObjectField(TEXT("samples"),Samples);
    FString Out; FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Out));
    bool Saved=FFileHelper::SaveStringToFile(Out,*ReportFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    FPlatformMisc::RequestExitWithStatus(false,Saved && bSharedChecksPassed?0:3);
}

