#include "ParityPlayback.h"
#include "ParityGame.h"
#include "ParityMovement.h"
#include "ParityState.h"
#include "ParityTerrain.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "InputKeyEventArgs.h"
#include "DynamicRHI.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"

static bool HasExactAttributes(const FParitySnapshot& Snapshot,const int32* Values)
{
    static const TCHAR* Names[]={TEXT("Strength"),TEXT("Intelligence"),TEXT("Willpower"),TEXT("Agility"),
        TEXT("Speed"),TEXT("Endurance"),TEXT("Personality"),TEXT("Luck")};
    if(Snapshot.Attributes.Num()!=UE_ARRAY_COUNT(Names)) return false;
    for(int32 I=0;I<UE_ARRAY_COUNT(Names);++I) {
        const int32* Value=Snapshot.Attributes.Find(FString(Names[I]));
        if(!Value || *Value!=Values[I]) return false;
    }
    return true;
}

static bool HasSkillRank(const FParitySnapshot& Snapshot,const FString& Key,int32 Rank)
{
    const FParitySkill* Skill=Snapshot.Skills.FindByPredicate([&](const FParitySkill& S){return S.SkillKey==Key;});
    return Skill && Skill->Rank==Rank;
}

static bool ReadBookKnowledge(const FParitySnapshot& Snapshot,int32& OutSchema,TArray<FString>& OutKeys)
{
    const UScriptStruct* Struct=FParitySnapshot::StaticStruct();
    const FIntProperty* Schema=CastField<FIntProperty>(Struct->FindPropertyByName(TEXT("BookKnowledgeSchemaVersion")));
    const FArrayProperty* Keys=CastField<FArrayProperty>(Struct->FindPropertyByName(TEXT("ReadSkillBookBaseKeys")));
    const FStrProperty* KeyType=Keys?CastField<FStrProperty>(Keys->Inner):nullptr;
    if(!Schema || !Keys || !KeyType) return false;
    OutSchema=Schema->GetPropertyValue_InContainer(&Snapshot);
    OutKeys.Reset();
    FScriptArrayHelper Values(Keys,Keys->ContainerPtrToValuePtr<void>(&Snapshot));
    for(int32 I=0;I<Values.Num();++I) OutKeys.Add(KeyType->GetPropertyValue(Values.GetRawPtr(I)));
    OutKeys.Sort();
    return true;
}

static TArray<FString> ExpectedBookChainKeys()
{
    return {TEXT("Oblivion.esm:024401"),TEXT("Oblivion.esm:024402"),TEXT("Oblivion.esm:024403"),
        TEXT("Oblivion.esm:024404"),TEXT("Oblivion.esm:024405")};
}

static bool SnapshotSkillsByKey(const FParitySnapshot& Snapshot,TMap<FString,int32>& Out)
{
    Out.Reset();
    if(Snapshot.Skills.Num()!=21) return false;
    for(const FParitySkill& Skill:Snapshot.Skills) {
        if(Skill.SkillKey.IsEmpty() || Out.Contains(Skill.SkillKey)) return false;
        Out.Add(Skill.SkillKey,Skill.Rank);
    }
    return Out.Num()==21;
}

static bool IntMapsEqual(const TMap<FString,int32>& A,const TMap<FString,int32>& B)
{
    if(A.Num()!=B.Num()) return false;
    for(const auto& Pair:A) { const int32* Value=B.Find(Pair.Key); if(!Value || *Value!=Pair.Value) return false; }
    return true;
}

static bool AttributesMatchBookChainAward(const TMap<FString,int32>& Start,const FParitySnapshot& Current)
{
    if(Start.Num()!=8 || Current.Attributes.Num()!=8) return false;
    TMap<FString,int32> Expected=Start;
    static const TCHAR* AwardAttributes[]={TEXT("Strength"),TEXT("Intelligence"),TEXT("Endurance")};
    for(const TCHAR* Name:AwardAttributes) {
        int32* Value=Expected.Find(FString(Name));
        if(!Value) return false;
        *Value+=4;
    }
    for(const auto& Pair:Expected) {
        const int32* Actual=Current.Attributes.Find(Pair.Key);
        if(!Actual || *Actual!=Pair.Value) return false;
    }
    return true;
}

AParityPlayback::AParityPlayback()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.TickGroup=TG_PostUpdateWork;
}
void AParityPlayback::BeginPlayback(AParityPlayer& InPlayer,FString InMode,FString InOutput)
{
    Player=&InPlayer; Mode=MoveTemp(InMode); Output=MoveTemp(InOutput);
    if (Mode.StartsWith(TEXT("bed-"))) {
        FApp::SetUseFixedTimeStep(true); FApp::SetFixedDeltaTime(1.0/60.0);
        if (Mode==TEXT("bed-no-pending")) {
            Player->State()->NewGame();
            BedTargetRef=TEXT("Oblivion.esm:0477E7");
            BedStage=Player->Travel(TEXT("Atlas:Oblivion.esm:005F4C")) ? 1 : -1;
        } else {
            // Start from the reconstructed title screen, then select the saved slot
            // with the same controller key bindings used by the ordinary menu.
            Player->OpenPage(EParityPage::Title);
            BedStage=0;
        }
        return;
    }
    if(Mode.StartsWith(TEXT("route"))) {
        FApp::SetUseFixedTimeStep(true); FApp::SetFixedDeltaTime(1.0/120.0);
        // An explicit helper is a diagnostic input. Normal gameplay retains its
        // existing speed cap until the originating state is independently read.
        float HelperSpeed;
        FString Gait;
        auto* Movement=CastChecked<UParityMovement>(Player->GetCharacterMovement());
        if(FParse::Param(FCommandLine::Get(),TEXT("ParityDurationBraking"))) {
            // Isolate the measured release curve while retaining normal turning friction.
            Movement->bUseSeparateBrakingFriction=true;
            Movement->BrakingFriction=0.f;
        }
        if(FParse::Value(FCommandLine::Get(),TEXT("ParityHelperCmS="),HelperSpeed)
            && FMath::IsFinite(HelperSpeed) && HelperSpeed>0
            && FParse::Value(FCommandLine::Get(),TEXT("ParityGroundGait="),Gait)
            && (Gait==TEXT("walk") || Gait==TEXT("run") || Gait==TEXT("sprint"))) {
            Movement->UseGroundGait(Gait==TEXT("walk"),HelperSpeed);
        }
    }
    if(Mode==TEXT("walkdoors")) {
        FParse::Value(FCommandLine::Get(),TEXT("FromCell="),InitialCell);
        FParse::Value(FCommandLine::Get(),TEXT("ViaDoor="),DoorRef);
        FParse::Value(FCommandLine::Get(),TEXT("ReturnDoor="),ReturnRef);
        FApp::SetUseFixedTimeStep(true); FApp::SetFixedDeltaTime(1.0/60.0);
        Player->Travel(TEXT("Atlas:")+InitialCell);
    }
    if(Mode==TEXT("waterfront") || Mode==TEXT("waterfront-negative")) {
        FApp::SetUseFixedTimeStep(true); FApp::SetFixedDeltaTime(1.0/60.0);
        if(Mode==TEXT("waterfront")) { DoorRef=TEXT("Oblivion.esm:0355F0"); ReturnRef=TEXT("Oblivion.esm:03756D"); }
        // RunWaterfront sends Tab, 4 and the selected travel key through the bound input stack on separate frames.
    }
    if(Mode.StartsWith(TEXT("land"))) {
        FApp::SetUseFixedTimeStep(true); FApp::SetFixedDeltaTime(1.0/60.0);
        if(Mode==TEXT("landwalk")) Player->Travel(TEXT("TamrielLandscape"));
        else {
            Player->OpenPage(EParityPage::Load);
            if (Player->SelectSlot(1) && Player->Confirm() && Player->Page==EParityPage::LoadConfirm && Player->SelectedSlot==1)
                Player->Confirm();
        }
    }
}
void AParityPlayback::Key(const FKey& Button,bool bDown)
{
    if (Player) DispatchKey(*Player,Button,bDown);
}
bool AParityPlayback::DispatchKey(AParityPlayer& InPlayer,const FKey& Button,bool bDown)
{
    APlayerController* PC=Cast<APlayerController>(InPlayer.GetController());
    if(!PC || !GEngine || !GEngine->GameViewport) return false;
    PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport, FInputDeviceId::CreateFromInternalId(0),Button,
        bDown?IE_Pressed:IE_Released,bDown?1.f:0.f,false,FPlatformTime::Cycles64()));
    return true;
}
void AParityPlayback::Record(const FString& Edge,double Delta)
{
    auto J=MakeShared<FJsonObject>(); const auto Feet=Player->GetActorLocation()-FVector::UpVector*Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    J->SetNumberField(TEXT("hold"),Hold+1); J->SetNumberField(TEXT("dt"),Delta); J->SetNumberField(TEXT("elapsed"),Elapsed);
    J->SetStringField(TEXT("edge"),Edge); J->SetNumberField(TEXT("frame"),Frame);
    J->SetNumberField(TEXT("x"),Feet.X); J->SetNumberField(TEXT("y"),Feet.Y); J->SetNumberField(TEXT("z"),Feet.Z);
    J->SetNumberField(TEXT("speed"),Player->GetVelocity().Size()); J->SetNumberField(TEXT("page"),int32(Player->Page));
    if(Mode.StartsWith(TEXT("route"))) {
        J->SetNumberField(TEXT("engine_frame"),double(GFrameCounter));
        J->SetNumberField(TEXT("yaw_degrees"),Player->GetActorRotation().Yaw);
        J->SetNumberField(TEXT("after_release_seconds"),ReleaseElapsed);
        if(Mode==TEXT("route-timeline") && Timeline.IsValidIndex(IntervalIndex)) {
            J->SetStringField(TEXT("interval"),Timeline[IntervalIndex].Phase);
            J->SetNumberField(TEXT("interval_elapsed"),IntervalElapsed);
        }
        auto* Movement=CastChecked<UParityMovement>(Player->GetCharacterMovement());
        J->SetArrayField(TEXT("movement_events"),Movement->DrainCollisionEvents());
    }
    if(Mode==TEXT("walkdoors") || Mode==TEXT("waterfront") || Mode==TEXT("waterfront-negative") || Mode.StartsWith(TEXT("bed-"))) {
        auto* Floor=Player->GetMovementBase();
        J->SetStringField(TEXT("cell"),Player->Scene->CurrentCellKey);
        J->SetNumberField(TEXT("leg"),Leg);
        J->SetStringField(TEXT("floor_component"),Floor?Floor->GetName():TEXT(""));
        if(Edge==TEXT("after_use")) {
            const auto P=Player->LastDoorPose.GetTranslation();
            J->SetArrayField(TEXT("immediate_arrival_xyz"),{MakeShared<FJsonValueNumber>(P.X),MakeShared<FJsonValueNumber>(P.Y),MakeShared<FJsonValueNumber>(P.Z)});
            J->SetNumberField(TEXT("immediate_arrival_yaw"),Player->LastDoorPose.Rotator().Yaw);
            J->SetStringField(TEXT("activated_ref"),Player->LastDoorRef);
        }
        J->SetBoolField(TEXT("authored_floor"),Floor && Floor->ComponentHasTag(TEXT("ArchivedGeometry")));
        J->SetNumberField(TEXT("horizontal_distance_from_start"),FVector::Dist2D(Player->GetActorLocation(),LegStart));
        FParityTarget Target; Player->Aim(Target); J->SetStringField(TEXT("aimed_ref"),Target.RefKey);
    }
    if (Mode.StartsWith(TEXT("bed-"))) {
        const FParitySnapshot& S=Player->State()->GetSnapshot();
        auto Attributes=MakeShared<FJsonObject>();
        for (const auto& Pair:S.Attributes) Attributes->SetNumberField(Pair.Key,Pair.Value);
        auto Allocations=MakeShared<FJsonObject>();
        for (const auto& Pair:S.LevelUpAllocations) Allocations->SetNumberField(Pair.Key,Pair.Value);
        auto QuestStages=MakeShared<FJsonObject>();
        for (const auto& Pair:S.QuestStages) QuestStages->SetNumberField(Pair.Key,Pair.Value);
        auto MuseumItems=MakeShared<FJsonObject>();
        for (const auto& Pair:S.MuseumItems) MuseumItems->SetNumberField(FString::FromInt(Pair.Key),Pair.Value);
        auto Vec3Json=[](const FVector& V) {
            TArray<TSharedPtr<FJsonValue>> Values;
            Values.Add(MakeShared<FJsonValueNumber>(V.X)); Values.Add(MakeShared<FJsonValueNumber>(V.Y)); Values.Add(MakeShared<FJsonValueNumber>(V.Z));
            return Values;
        };
        auto StringArrayJson=[](const TArray<FString>& Source) {
            TArray<TSharedPtr<FJsonValue>> Values;
            for (const FString& Value:Source) Values.Add(MakeShared<FJsonValueString>(Value));
            return Values;
        };
        TArray<TSharedPtr<FJsonValue>> Inventory;
        for (const FParityItem& Item:S.Inventory) {
            auto O=MakeShared<FJsonObject>(); O->SetStringField(TEXT("ref"),Item.RefKey); O->SetStringField(TEXT("base"),Item.BaseKey);
            O->SetStringField(TEXT("owner"),Item.OwnerKey); O->SetStringField(TEXT("name"),Item.DisplayName);
            Inventory.Add(MakeShared<FJsonValueObject>(O));
        }
        TArray<TSharedPtr<FJsonValue>> Skills;
        for (const FParitySkill& Skill:S.Skills) {
            auto O=MakeShared<FJsonObject>(); O->SetStringField(TEXT("key"),Skill.SkillKey); O->SetNumberField(TEXT("rank"),Skill.Rank);
            Skills.Add(MakeShared<FJsonValueObject>(O));
        }
        TArray<TSharedPtr<FJsonValue>> CollectedRefs;
        for (const FString& Ref:S.CollectedRefs) CollectedRefs.Add(MakeShared<FJsonValueString>(Ref));
        TArray<TSharedPtr<FJsonValue>> NPCs;
        for (const FParityNPC& NPC:S.NPCs) {
            auto O=MakeShared<FJsonObject>(); O->SetStringField(TEXT("ref"),NPC.RefKey); O->SetStringField(TEXT("cell"),NPC.Cell);
            O->SetNumberField(TEXT("health"),NPC.Health); O->SetBoolField(TEXT("dead"),NPC.bDead);
            O->SetArrayField(TEXT("location"),Vec3Json(NPC.Transform.GetLocation()));
            O->SetArrayField(TEXT("rotation_euler"),Vec3Json(NPC.Transform.Rotator().Euler()));
            O->SetArrayField(TEXT("scale"),Vec3Json(NPC.Transform.GetScale3D())); NPCs.Add(MakeShared<FJsonValueObject>(O));
        }
        TArray<TSharedPtr<FJsonValue>> SE38Done;
        for (int32 Value:S.SE38Done) SE38Done.Add(MakeShared<FJsonValueNumber>(Value));
        if(Mode==TEXT("bed-bookchain") || Mode==TEXT("bed-bookchain-reload")) {
            int32 BookSchema=0; TArray<FString> BookKeys;
            const bool bBookFields=ReadBookKnowledge(S,BookSchema,BookKeys);
            J->SetBoolField(TEXT("book_knowledge_fields_available"),bBookFields);
            if(bBookFields) {
                J->SetNumberField(TEXT("book_knowledge_schema"),BookSchema);
                J->SetArrayField(TEXT("read_skill_book_base_keys"),StringArrayJson(BookKeys));
            }
        }
        J->SetNumberField(TEXT("level"),S.Level);
        J->SetNumberField(TEXT("training_schema"),S.TrainingStateSchemaVersion);
        J->SetNumberField(TEXT("gold"),S.PlayerGold);
        J->SetNumberField(TEXT("training_level"),S.TrainingLevel);
        J->SetNumberField(TEXT("lessons_used_this_level"),S.TrainingLessonsUsedThisLevel);
        J->SetBoolField(TEXT("pending"),S.bLevelUpPending);
        J->SetBoolField(TEXT("rest_levelup_open"),S.bRestLevelUpOpen);
        J->SetNumberField(TEXT("xp"),S.LevelingExperiencePool);
        J->SetNumberField(TEXT("progression_schema"),S.ProgressionStateSchemaVersion);
        J->SetObjectField(TEXT("attributes"),Attributes);
        J->SetObjectField(TEXT("level_up_allocations"),Allocations);
        J->SetNumberField(TEXT("levelup_points_remaining"),Player->State()->LevelUpPointsRemaining());
        J->SetStringField(TEXT("snapshot_player_cell"),S.PlayerCell);
        J->SetArrayField(TEXT("snapshot_player_location"),Vec3Json(S.PlayerTransform.GetLocation()));
        J->SetNumberField(TEXT("snapshot_player_yaw"),S.PlayerTransform.Rotator().Yaw);
        J->SetObjectField(TEXT("quest_stages"),QuestStages);
        J->SetArrayField(TEXT("inventory"),Inventory);
        J->SetArrayField(TEXT("skills"),Skills);
        J->SetArrayField(TEXT("collected_refs"),CollectedRefs);
        J->SetArrayField(TEXT("saved_npc_actors"),NPCs);
        J->SetArrayField(TEXT("se38_journal"),StringArrayJson(S.SE38Journal));
        J->SetArrayField(TEXT("se38_journal_keys"),StringArrayJson(S.SE38JournalKeys));
        J->SetArrayField(TEXT("se38_done"),SE38Done);
        J->SetNumberField(TEXT("se38_stage"),S.SE38Stage); J->SetBoolField(TEXT("se38_complete"),S.bSE38Complete);
        J->SetNumberField(TEXT("museum_contributions"),S.MuseumContributions); J->SetBoolField(TEXT("museum_target"),S.bMuseumTarget);
        J->SetObjectField(TEXT("museum_items"),MuseumItems);
        J->SetNumberField(TEXT("game_weekday"),S.GameWeekday);
        J->SetNumberField(TEXT("game_minute_of_day"),S.GameMinuteOfDay);
        J->SetNumberField(TEXT("game_clock_remainder_seconds"),S.GameClockRemainderSeconds);
        J->SetStringField(TEXT("status"),Player->Status);
        J->SetNumberField(TEXT("target_count"),Player->Scene->GetTargets().Num());
        J->SetNumberField(TEXT("loaded_slot"),Player->LoadedSlot);
        J->SetNumberField(TEXT("selected_slot"),Player->SelectedSlot);
        J->SetArrayField(TEXT("player_actor_location"),Vec3Json(Player->GetActorLocation()));
        J->SetNumberField(TEXT("player_control_yaw"),Player->GetControlRotation().Yaw);
        J->SetNumberField(TEXT("player_control_pitch"),Player->GetControlRotation().Pitch);
        FParityTarget CurrentTarget;
        const bool bHasAim=Player->Aim(CurrentTarget);
        J->SetBoolField(TEXT("aim_succeeded"),bHasAim);
        J->SetStringField(TEXT("current_aim_ref"),bHasAim?CurrentTarget.RefKey:FString());
        J->SetStringField(TEXT("current_aim_action"),bHasAim?CurrentTarget.Action:FString());
        J->SetStringField(TEXT("current_aim_prompt"),bHasAim?CurrentTarget.PromptAction:FString());
    }
    if(Mode.StartsWith(TEXT("land"))) {
        J->SetStringField(TEXT("cell"),Player->Scene->CurrentCellKey);
        if(const auto* Terrain=Player->Scene->GetTerrain()) {
            J->SetNumberField(TEXT("tile_x"),Terrain->PlayerTile().X); J->SetNumberField(TEXT("tile_y"),Terrain->PlayerTile().Y);
            J->SetNumberField(TEXT("active_tiles"),Terrain->ActiveTileCount()); J->SetNumberField(TEXT("total_tiles"),Terrain->TileCount());
            const auto* Ground=Player->GetMovementBase();
            J->SetBoolField(TEXT("terrain_support"),Ground && Ground->GetOwner()==Terrain);
            J->SetNumberField(TEXT("slot"),Player->LoadedSlot);
            const FVector Origin=Terrain->ConversionOriginTES(); TArray<TSharedPtr<FJsonValue>> Samples;
            for(int DX=-1;DX<=1;++DX) for(int DY=-1;DY<=1;++DY) {
                int TX=Terrain->PlayerTile().X+DX, TY=Terrain->PlayerTile().Y+DY; float Z=0;
                if(!Terrain->SampleHeight(TX,TY,16,16,Z)) continue;
                FVector Vertex((TX*4096.+16*128.-Origin.X)*1.42875,-(TY*4096.+16*128.-Origin.Y)*1.42875,(Z-Origin.Z)*1.42875);
                FCollisionQueryParams Q; Q.AddIgnoredActor(Player); FHitResult Hit;
                bool bGot=GetWorld()->LineTraceSingleByChannel(Hit,Vertex+FVector(0,0,2500),Vertex-FVector(0,0,2500),ECC_Visibility,Q);
                auto S=MakeShared<FJsonObject>(); S->SetNumberField(TEXT("tile_x"),TX); S->SetNumberField(TEXT("tile_y"),TY);
                S->SetNumberField(TEXT("sample_height_tes"),Z); S->SetBoolField(TEXT("hit_terrain"),bGot && Hit.GetActor()==Terrain);
                S->SetNumberField(TEXT("hit_z_cm"),Hit.ImpactPoint.Z); Samples.Add(MakeShared<FJsonValueObject>(S));
            }
            J->SetArrayField(TEXT("vertex_probes"),Samples);
        }
    }
    Frames.Add(MakeShared<FJsonValueObject>(J));
}
void AParityPlayback::Capture(const FString& Name)
{
    const FString File=FPaths::GetPath(Output)/(Name+TEXT(".png"));
    FScreenshotRequest::RequestScreenshot(File,false,false);
}
void AParityPlayback::Finish()
{
    auto J=MakeShared<FJsonObject>();
    J->SetStringField(TEXT("mode"),Mode);
    J->SetStringField(TEXT("phase"),Mode);
    J->SetStringField(TEXT("save_dir"),FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()));
    if(Mode.StartsWith(TEXT("route"))) {
        auto* Movement=CastChecked<UParityMovement>(Player->GetCharacterMovement());
        Movement->EndCollisionCapture();
        J->SetNumberField(TEXT("dropped_events"),Movement->GetDroppedCollisionEvents());
        J->SetNumberField(TEXT("step_height_cm"),Movement->MaxStepHeight);
        J->SetNumberField(TEXT("walkable_floor_degrees"),Movement->GetWalkableFloorAngle());
        J->SetNumberField(TEXT("capsule_radius_cm"),Player->GetCapsuleComponent()->GetScaledCapsuleRadius());
        J->SetNumberField(TEXT("capsule_half_height_cm"),Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
        J->SetNumberField(TEXT("max_speed_cm_s"),Movement->GetMaxSpeed());
        J->SetNumberField(TEXT("max_acceleration_cm_s2"),Movement->GetMaxAcceleration());
        J->SetNumberField(TEXT("max_braking_cm_s2"),Movement->GetMaxBrakingDeceleration());
        J->SetNumberField(TEXT("ground_friction"),Movement->GroundFriction);
        J->SetBoolField(TEXT("separate_braking"),Movement->bUseSeparateBrakingFriction);
        J->SetNumberField(TEXT("braking_friction"),Movement->BrakingFriction);
        J->SetNumberField(TEXT("braking_friction_factor"),Movement->BrakingFrictionFactor);
    }
    J->SetArrayField(TEXT("frames"),Frames);
    J->SetStringField(TEXT("rhi"),GDynamicRHI ? GDynamicRHI->GetName() : TEXT("None"));
    FString Text; FJsonSerializer::Serialize(J,TJsonWriterFactory<>::Create(&Text));
    const bool Ok=FFileHelper::SaveStringToFile(Text,*Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    FPlatformMisc::RequestExitWithStatus(false,Ok?0:4);
    SetActorTickEnabled(false);
}
void AParityPlayback::Tick(float Delta)
{
    Super::Tick(Delta); if(!Player) return; ++Frame;
    if(Mode.StartsWith(TEXT("bed-"))) { RunWaterfrontBed(Delta); return; }
    if(Mode==TEXT("route-timeline")) { RunTimeline(Delta); return; }
    if(Mode==TEXT("walkdoors")) { WalkDoors(Delta); return; }
    if(Mode==TEXT("waterfront") || Mode==TEXT("waterfront-negative")) { RunWaterfront(Delta); return; }
    if(Mode.StartsWith(TEXT("land"))) { WalkLandscape(Delta); return; }
    if(Mode==TEXT("visual")) {
        if(Frame==35) { Capture(TEXT("house")); Record(TEXT("house"),Delta); }
        if(Frame==40) Key(EKeys::Tab,true);
        if(Frame==41) Key(EKeys::Tab,false);
        if(Frame==55) { Capture(TEXT("menu")); Record(TEXT("menu"),Delta); }
        if(Frame==60) Key(EKeys::Four,true);
        if(Frame==61) Key(EKeys::Four,false);
        if(Frame==64) Key(EKeys::Five,true);
        if(Frame==65) Key(EKeys::Five,false);
        if(Frame==85) { Capture(TEXT("museum")); Record(TEXT("museum"),Delta); }
        if(Frame>=105) Finish();
        return;
    }
    static constexpr double Duration[]={.40088,2.00076,1.20056};
    // These are the actual host-requested intervals in the November 24 repeat
    // experiment. This separate active-simulation hypothesis records how far
    // an unpressed character gets. It never supplies endpoints to the player.
    static constexpr double ReleaseTimes[]={0.120,0.600};
    if(bObservingRelease) {
        ReleaseElapsed+=Delta;
        Record(TEXT("unheld"),Delta);
        if(ReleaseElapsed>=ReleaseTimes[ReleaseSample]-0.000001) {
            Record(TEXT("observation"),0);
            if(++ReleaseSample>=UE_ARRAY_COUNT(ReleaseTimes)) { Finish(); return; }
        }
        GetWorld()->GetWorldSettings()->SetTimeDilation(float(FMath::Clamp((ReleaseTimes[ReleaseSample]-ReleaseElapsed)*120.,0.001,1.)));
        return;
    }
    if(!bStarted) {
        if(Frame<25) return;
        StartRoute();
        bStarted=true; Record(TEXT("start"),0); Key(EKeys::W,true);
    } else {
        Elapsed+=Delta; Record(TEXT("held"),Delta);
        if(Elapsed>=Duration[Hold]-0.000001) {
            Key(EKeys::W,false); Record(TEXT("release"),0);
            if(Mode==TEXT("route-response")) {
                bObservingRelease=true;
                GetWorld()->GetWorldSettings()->SetTimeDilation(1.f);
                return;
            }
            if(++Hold>=3) { Finish(); return; }
            Elapsed=0; Record(TEXT("start"),0); Key(EKeys::W,true);
        }
    }
    GetWorld()->GetWorldSettings()->SetTimeDilation(static_cast<float>(FMath::Clamp((Duration[Hold]-Elapsed)*120.0,0.001,1.0)));
}

void AParityPlayback::StartRoute()
{
    const double HalfHeight=Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    Player->RestorePose(FTransform(FRotator(0,StartYawDegrees,0),FVector(-37.461825,-751.1653125,-301.8663+HalfHeight)));
    CastChecked<UParityMovement>(Player->GetCharacterMovement())->BeginCollisionCapture();
}

bool AParityPlayback::ReadTimeline()
{
    FString Path,Text;
    TSharedPtr<FJsonObject> Document;
    if(!FParse::Value(FCommandLine::Get(),TEXT("ParityTimeline="),Path) ||
       !FFileHelper::LoadFileToString(Text,*Path) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Document) || !Document) return false;
    const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;
    if(!Document->TryGetNumberField(TEXT("hz"),TimelineHz) || !(TimelineHz>=20 && TimelineHz<=500) ||
       !Document->TryGetArrayField(TEXT("intervals"),Rows) || Rows->Num()!=9) return false;
    if (Document->HasField(TEXT("initial_yaw_degrees")) &&
        (!Document->TryGetNumberField(TEXT("initial_yaw_degrees"), StartYawDegrees) ||
         !FMath::IsFinite(StartYawDegrees) || FMath::Abs(StartYawDegrees) > 180.0)) return false;
    const TCHAR* Phases[]={TEXT("before"),TEXT("held"),TEXT("after")};
    for(int32 I=0; I<Rows->Num(); ++I) {
        const auto Row=(*Rows)[I]->AsObject();
        FParityInputInterval Interval;
        if(!Row || !Row->TryGetStringField(TEXT("phase"),Interval.Phase) || Interval.Phase!=Phases[I%3] ||
           !Row->TryGetNumberField(TEXT("seconds"),Interval.Seconds) || !FMath::IsFinite(Interval.Seconds) ||
           Interval.Seconds<0 || Interval.Seconds>30 ||
           (Interval.Phase==TEXT("held") && Interval.Seconds==0)) return false;
        if (Row->HasField(TEXT("frame_seconds")))
        {
            const TArray<TSharedPtr<FJsonValue>>* Steps = nullptr;
            if (!Row->TryGetArrayField(TEXT("frame_seconds"), Steps) || !Steps ||
                Steps->Num()>30000) return false;
            double Total = 0;
            for (const auto& Step : *Steps)
            {
                double Seconds = 0;
                if (!Step || !Step->TryGetNumber(Seconds) || !FMath::IsFinite(Seconds) ||
                    Seconds<=0 || Seconds>30) return false;
                Interval.FrameSeconds.Add(Seconds);
                Total += Seconds;
            }
            if (FMath::Abs(Total - Interval.Seconds)>0.000001) return false;
            Interval.bRecordedFrames = true;
        }
        Interval.Hold=1+I/3;
        Timeline.Add(MoveTemp(Interval));
    }
    return true;
}

void AParityPlayback::RunTimeline(float Delta)
{
    if(Frame<25) return;
    if(!bStarted) {
        if(!ReadTimeline()) { FPlatformMisc::RequestExitWithStatus(false,3); return; }
        StartRoute();
        bStarted=true;
        Record(TEXT("baseline"),0);
    } else {
        const FParityInputInterval& Running = Timeline[IntervalIndex];
        if (Running.bRecordedFrames)
        {
            if (!Running.FrameSeconds.IsValidIndex(RecordedFrameIndex) ||
                !FMath::IsNearlyEqual(static_cast<double>(Delta), Running.FrameSeconds[RecordedFrameIndex], 0.000001))
            {
                UE_LOG(LogTemp, Error, TEXT("Recorded world delta differed at interval %d frame %d: actual %.9f"), IntervalIndex, RecordedFrameIndex, Delta);
                FPlatformMisc::RequestExitWithStatus(false, 3);
                return;
            }
            ++RecordedFrameIndex;
        }
        IntervalElapsed+=Delta;
        Elapsed+=Delta;
        Record(TEXT("frame"),Delta);
    }
    auto IntervalComplete = [&]() {
        const auto& Active = Timeline[IntervalIndex];
        return Active.bRecordedFrames ? RecordedFrameIndex == Active.FrameSeconds.Num() :
            IntervalElapsed+0.0000005>=Active.Seconds;
    };
    while(Timeline.IsValidIndex(IntervalIndex) && IntervalComplete()) {
        const auto& Finished=Timeline[IntervalIndex];
        if(Finished.Phase==TEXT("held")) Key(EKeys::W,false);
        Record(Finished.Phase==TEXT("after") ? TEXT("readback") : TEXT("end"),0);
        ++IntervalIndex;
        RecordedFrameIndex=0;
        IntervalElapsed=0;
        if(!Timeline.IsValidIndex(IntervalIndex)) { Finish(); return; }
        const auto& Next=Timeline[IntervalIndex];
        Hold=Next.Hold-1;
        if(Next.Phase==TEXT("held")) Key(EKeys::W,true);
        Record(TEXT("begin"),0);
    }
    const double Remaining=Timeline[IntervalIndex].Seconds-IntervalElapsed;
    // Keep the process clock fixed at 120 Hz. Choose one complete physics tick
    // at the requested simulation rate or the last partial tick of an interval.
    const auto& Active = Timeline[IntervalIndex];
    const double NextDelta = Active.bRecordedFrames ? Active.FrameSeconds[RecordedFrameIndex] :
        FMath::Min(Remaining,1./TimelineHz);
    GetWorld()->GetWorldSettings()->SetTimeDilation(float(FMath::Max(0.0001,120.*NextDelta)));
}

void AParityPlayback::WalkLandscape(float Delta)
{
    const auto* Terrain=Player->Scene->GetTerrain();
    if(!Terrain) { Record(TEXT("terrain_unavailable"),Delta); Finish(); return; }
    if(Frame==65) {
        Record(TEXT("grounded"),Delta);
        if(Mode==TEXT("landload")) { Finish(); return; }
        Player->GetController()->SetControlRotation(FRotator(0,0,0));
        Key(EKeys::W,true);
    }
    if(Frame>65 && Frame%60==0) Record(TEXT("walking"),Delta);
    if(Frame>65 && Terrain->PlayerTile().X>=18) {
        Key(EKeys::W,false);
        Player->OpenPage(EParityPage::Save); Player->SelectSlot(1);
        const bool Saved=Player->Confirm(); Record(Saved?TEXT("crossed_saved"):TEXT("save_failed"),Delta);
        Finish();
    } else if(Frame>1500) { Key(EKeys::W,false); Record(TEXT("timeout"),Delta); Finish(); }
}

void AParityPlayback::WalkDoors(float Delta)
{
    if(bAfterReturnSettling)
    {
        ++LegFrame;
        if(LegFrame==30) { Capture(TEXT("waterfront-return-settled")); Record(TEXT("post_return_settled"),Delta); Finish(); }
        return;
    }
    ++LegFrame;
    if (LegFrame<36) return;
    if (LegFrame==36) {
        LegStart=Player->GetActorLocation();
        LegStartCell=Player->Scene->CurrentCellKey;
        Capture(Leg==0 ? TEXT("outbound") : TEXT("inbound")); Record(TEXT("settled"),Delta);
    }
    const FString Wanted=Leg==0 ? DoorRef : ReturnRef;
    if (ActionFrame) {
        if(LegFrame==ActionFrame+1) Key(EKeys::E,false);
        if(LegFrame<ActionFrame+5) return;
        Record(TEXT("after_use"),Delta);
        if(Player->Scene->CurrentCellKey==LegStartCell || Leg==1)
        {
            if(Mode==TEXT("waterfront") && Leg==1) { bAfterReturnSettling=true; LegFrame=0; return; }
            Finish(); return;
        }
        ++Leg; LegFrame=0; ActionFrame=0; bWalking=false; bBacking=false; return;
    }
    const auto Targets=Player->Scene->GetTargets();
    const auto* T=Targets.FindByPredicate([&](const FParityTarget& V){return V.RefKey==Wanted;});
    if(!T) { Record(TEXT("missing_door"),Delta); Finish(); return; }
    const FVector ToDoor=T->Location-Player->GetActorLocation();
    const FVector Eyes=Player->GetActorLocation()+FVector(0,0,60);
    Player->GetController()->SetControlRotation((T->Location-Eyes).Rotation());
    FParityTarget Hit; Player->Aim(Hit);
    if(LegFrame==36) {
        // Move away first when the authored return marker spawns within reach.
        bBacking=(ToDoor.Size2D()<160);
        Key(bBacking?EKeys::S:EKeys::W,true); bWalking=true;
    }
    if(bBacking && (FVector::Dist2D(Player->GetActorLocation(),LegStart)>55. || LegFrame>75)) {
        Key(EKeys::S,false); Key(EKeys::W,true); bBacking=false;
    }
    if(LegFrame%6==0) Record(TEXT("walking"),Delta);
    if(!bBacking && LegFrame>45 && Hit.RefKey==Wanted && ToDoor.Size2D()<190) {
        Key(EKeys::W,false); bWalking=false;
        Record(TEXT("before_use"),Delta); Key(EKeys::E,true); ActionFrame=LegFrame;
    } else if(LegFrame>420) {
        if(bWalking) Key(bBacking?EKeys::S:EKeys::W,false);
        Record(TEXT("walk_timeout"),Delta); Finish();
    }
}

void AParityPlayback::RunWaterfront(float Delta)
{
    // Exercise the public Travel menu bindings rather than calling Choose or Travel directly.
    if(Frame==1) Key(EKeys::Tab,true);
    if(Frame==2) Key(EKeys::Tab,false);
    if(Frame==3) Key(EKeys::Four,true);
    if(Frame==4) { Key(EKeys::Four,false); Capture(Mode==TEXT("waterfront-negative")?TEXT("waterfront-negative-menu"):TEXT("waterfront-travel-menu")); Record(TEXT("travel_menu_visible"),Delta); }
    const FKey RouteChoice=Mode==TEXT("waterfront-negative")?EKeys::Nine:EKeys::Zero;
    if(Frame==5) Key(RouteChoice,true);
    if(Frame==6) Key(RouteChoice,false);
    if(Frame==8)
    {
        Record(Mode==TEXT("waterfront-negative")?TEXT("menu_nine_result"):TEXT("menu_zero_result"),Delta);
        const FString ExpectedCell=Mode==TEXT("waterfront-negative")?TEXT("TamrielLandscape"):TEXT("Atlas:Oblivion.esm:005F4E");
        if(Player->Scene->CurrentCellKey!=ExpectedCell || Player->Page!=EParityPage::Play)
        {
            Record(TEXT("menu_route_failed"),Delta); Finish(); return;
        }
        if(Mode==TEXT("waterfront-negative")) { Record(TEXT("legacy_nine_control"),Delta); Finish(); return; }
    }
    if(Frame==30) { Capture(TEXT("waterfront-geographic-start")); Record(TEXT("geographic_start"),Delta); }
    if(Frame<31) return;
    WalkDoors(Delta);
}

void AParityPlayback::RunWaterfrontBed(float Delta)
{
    if (BedStage<0) { Record(TEXT("bed_setup_failed"),Delta); Finish(); return; }
    if (BedStage==0)
    {
        // The menu transitions are sent as ordinary bound keyboard input. Most phases
        // load slot A (1); the final phase selects slot B (2) before Yes.
        if(Frame==1 || Frame==3) Key(EKeys::Down,true);
        if(Frame==2 || Frame==4) Key(EKeys::Down,false);
        if(Frame==5) Key(EKeys::Enter,true);
        if(Frame==6) Key(EKeys::Enter,false);
        if(Mode==TEXT("bed-level3") || Mode==TEXT("bed-bookchain-reload")) {
            if(Frame==7) Key(EKeys::Down,true);
            if(Frame==8) Key(EKeys::Down,false);
            if(Frame==9 || Frame==11) Key(EKeys::Enter,true);
            if(Frame==10 || Frame==12) Key(EKeys::Enter,false);
        } else {
            if(Frame==7 || Frame==9) Key(EKeys::Enter,true);
            if(Frame==8 || Frame==10) Key(EKeys::Enter,false);
        }
        if(Frame<20) return;
        if(Player->Page!=EParityPage::Play) { Record(TEXT("title_load_failed"),Delta); Finish(); return; }
        Record(TEXT("fresh_title_slot_load"),Delta);
        if(Mode==TEXT("bed-award") || Mode==TEXT("bed-cancel"))
        {
            static const int32 PostLessonAttributes[]={55,40,40,30,30,55,50,50};
            const FParitySnapshot& S=Player->State()->GetSnapshot();
            const bool bPostLessonSource=Player->LoadedSlot==1 && S.Level==1 && S.bLevelUpPending &&
                S.ProgressionStateSchemaVersion==1 && S.LevelingExperiencePool==5101.74169921875f &&
                S.TrainingStateSchemaVersion==1 && S.PlayerGold==3 && S.TrainingLevel==1 &&
                S.TrainingLessonsUsedThisLevel==1 &&
                HasExactAttributes(S,PostLessonAttributes) && HasSkillRank(S,TEXT("armorer"),31);
            if(!bPostLessonSource) { Record(TEXT("postlesson_source_slot_mismatch"),Delta); Finish(); return; }
            Record(TEXT("postlesson_source_slot_verified_without_reseed"),Delta);
        }
        if(Mode==TEXT("bed-level3"))
        {
            static const int32 Level2Attributes[]={59,44,40,30,30,59,50,50};
            const FParitySnapshot& S=Player->State()->GetSnapshot();
            const bool bFreshSlotB=Player->LoadedSlot==2 && Player->Scene->CurrentCellKey==TEXT("Atlas:Oblivion.esm:0477C9") &&
                S.Level==2 && S.bLevelUpPending && S.ProgressionStateSchemaVersion==1 &&
                S.LevelingExperiencePool==3101.74169921875f && HasExactAttributes(S,Level2Attributes) &&
                S.TrainingStateSchemaVersion==1 && S.PlayerGold==3 && S.TrainingLevel==2 &&
                S.TrainingLessonsUsedThisLevel==0;
            if(!bFreshSlotB) {
                Record(TEXT("fresh_slot_b_state_mismatch"),Delta); Finish(); return;
            }
            BedTargetRef=TEXT("Oblivion.esm:0370ED"); BedStage=2; BedLegFrame=0; bBedWalking=false;
            Record(TEXT("fresh_slot_b_state_verified"),Delta);
            return;
        }
        if(Mode==TEXT("bed-bookchain")) {
            const FParitySnapshot& S=Player->State()->GetSnapshot();
            int32 BookSchema=0; TArray<FString> BookKeys; TMap<FString,int32> SkillMap;
            const bool bBookFields=ReadBookKnowledge(S,BookSchema,BookKeys);
            const TArray<FString> ExpectedKeys=ExpectedBookChainKeys();
            const bool bSource=Player->LoadedSlot==1 && S.Level==3 && S.bLevelUpPending &&
                S.ProgressionStateSchemaVersion==1 && S.LevelingExperiencePool==2469.83154296875f &&
                HasSkillRank(S,TEXT("heavy_armor"),48) && bBookFields && BookSchema==1 &&
                BookKeys==ExpectedKeys && SnapshotSkillsByKey(S,SkillMap) && S.Attributes.Num()==8;
            if(!bSource) { Record(TEXT("bookchain_source_slot_mismatch"),Delta); Finish(); return; }
            BookChainStartAttributes=S.Attributes;
            BookChainStartSkills=MoveTemp(SkillMap);
            BookChainStartKeys=MoveTemp(BookKeys);
            bBookChainSourceCaptured=true;
            BedStage=7;
            Record(TEXT("bookchain_source_verified_without_reseed"),Delta);
            return;
        }
        if(Mode==TEXT("bed-bookchain-reload")) {
            const FParitySnapshot& S=Player->State()->GetSnapshot();
            int32 BookSchema=0; TArray<FString> BookKeys; TMap<FString,int32> SkillMap;
            const bool bBookFields=ReadBookKnowledge(S,BookSchema,BookKeys);
            const bool bLoaded=Player->LoadedSlot==2 && S.Level==4 && !S.bLevelUpPending &&
                !S.bRestLevelUpOpen && S.ProgressionStateSchemaVersion==1 &&
                S.LevelingExperiencePool==119.520263671875f && bBookFields && BookSchema==1 &&
                BookKeys==ExpectedBookChainKeys() && SnapshotSkillsByKey(S,SkillMap) && S.Attributes.Num()==8;
            if(!bLoaded) { Record(TEXT("bookchain_fresh_slot2_mismatch"),Delta); Finish(); return; }
            BookChainStartAttributes=S.Attributes;
            BookChainStartSkills=MoveTemp(SkillMap);
            BookChainStartKeys=MoveTemp(BookKeys);
            Record(TEXT("bookchain_fresh_slot2_verified"),Delta);
            FParityTarget Target; const bool bAimed=Player->Aim(Target);
            if(!bAimed || Target.RefKey!=TEXT("Oblivion.esm:0370ED") || Target.Action!=TEXT("RestBed") ||
                Player->Scene->CurrentCellKey!=TEXT("Atlas:Oblivion.esm:0477C9"))
            { Record(TEXT("bookchain_no_pending_bed_target_unavailable"),Delta); Finish(); return; }
            Record(TEXT("bookchain_before_no_pending_rest"),Delta);
            BedActionFrame=Frame; Key(EKeys::E,true); bBedKeyHeld=true; BedStage=8;
            Record(TEXT("bookchain_no_pending_rest_dispatched"),Delta);
            return;
        }
        // The training/shop fixture has no authored citywide walking connection to the
        // shack. This named atlas transition is the bounded diagnostic setup; the outer
        // door and bed are then reached and used through normal W/E input bindings.
        Record(TEXT("before_diagnostic_waterfront_travel"),Delta);
        if(!Player->Travel(TEXT("Atlas:Oblivion.esm:005F4C"))) { Record(TEXT("diagnostic_waterfront_travel_failed"),Delta); Finish(); return; }
        Record(TEXT("diagnostic_waterfront_exterior_start"),Delta);
        BedTargetRef=TEXT("Oblivion.esm:0477E7"); BedStage=1; BedLegFrame=0; bBedWalking=false;
        return;
    }
    if(BedStage==7)
    {
        if(Frame==21) Key(EKeys::Tab,true);
        if(Frame==22) Key(EKeys::Tab,false);
        if(Frame==23) Key(EKeys::Four,true);
        if(Frame==24) Key(EKeys::Four,false);
        if(Frame==24 && Player->Page==EParityPage::Travel) Record(TEXT("bookchain_normal_travel_menu_opened"),Delta);
        if(Frame==25) Key(EKeys::Six,true);
        if(Frame==26) Key(EKeys::Six,false);
        if(Frame<27) return;
        if (Player->Page==EParityPage::Atlas)
        {
            const int32 ShackExterior=Player->AtlasCells.IndexOfByKey(FString(TEXT("Oblivion.esm:005F4C")));
            if (ShackExterior==INDEX_NONE) { Record(TEXT("shack_exterior_missing_from_atlas"),Delta); Finish(); return; }
            const int32 Distance=ShackExterior-Player->AtlasIndex;
            for (int32 Step=0; Step<FMath::Abs(Distance)/20; ++Step) Player->Choose(Distance>0 ? 4 : 3);
            for (int32 Step=0; Step<FMath::Abs(Distance)%20; ++Step) Player->Choose(Distance>0 ? 2 : 1);
            if (Player->AtlasIndex==ShackExterior) Player->Confirm();
        }
        if(Player->Page!=EParityPage::Play || Player->Scene->CurrentCellKey!=TEXT("Atlas:Oblivion.esm:005F4C"))
        { Record(TEXT("bookchain_normal_waterfront_travel_failed"),Delta); Finish(); return; }
        BedTargetRef=TEXT("Oblivion.esm:0477E7"); BedStage=1; BedLegFrame=0; bBedWalking=false;
        Record(TEXT("bookchain_normal_travel_menu_reached_waterfront"),Delta);
        return;
    }
    if(BedStage==8)
    {
        if(bBedKeyHeld && Frame>BedActionFrame) { Key(EKeys::E,false); bBedKeyHeld=false; }
        if(Frame<BedActionFrame+5) return;
        const FParitySnapshot& S=Player->State()->GetSnapshot();
        int32 BookSchema=0; TArray<FString> BookKeys; TMap<FString,int32> SkillMap;
        const bool bBookFields=ReadBookKnowledge(S,BookSchema,BookKeys);
        const bool bNoPending=Player->Page==EParityPage::Play && S.Level==4 && !S.bLevelUpPending &&
            !S.bRestLevelUpOpen && S.ProgressionStateSchemaVersion==1 &&
            S.LevelingExperiencePool==119.520263671875f && BookSchema==1 && bBookFields &&
            BookKeys==BookChainStartKeys && SnapshotSkillsByKey(S,SkillMap) && IntMapsEqual(SkillMap,BookChainStartSkills) &&
            IntMapsEqual(S.Attributes,BookChainStartAttributes) && Player->Status==TEXT("Rested for one hour");
        Record(bNoPending?TEXT("bookchain_no_pending_rest_preserved_state"):TEXT("bookchain_no_pending_rest_state_mismatch"),Delta);
        Finish();
        return;
    }
    if(BedStage==1 || BedStage==2)
    {
        ++BedLegFrame;
        const TArray<FParityTarget> Targets=Player->Scene->GetTargets();
        const FParityTarget* Target=Targets.FindByPredicate([&](const FParityTarget& T){return T.RefKey==BedTargetRef;});
        if(!Target) { Record(TEXT("bed_target_missing"),Delta); Finish(); return; }
        if(!Player->GetController()) { Record(TEXT("player_controller_missing"),Delta); Finish(); return; }
        const FVector Eyes=Player->GetActorLocation()+FVector(0,0,60);
        Player->GetController()->SetControlRotation((Target->Location-Eyes).Rotation());
        FParityTarget Hit; const bool bAimed=Player->Aim(Hit);
        const double Distance2D=FVector::Dist2D(Target->Location,Player->GetActorLocation());
        if(!bBedWalking && !(bAimed && Hit.RefKey==BedTargetRef && Distance2D<190.0))
        {
            Record(BedStage==1?TEXT("outer_door_approach_begin"):TEXT("bed_approach_begin"),Delta);
            Key(EKeys::W,true); bBedWalking=true; return;
        }
        if(BedLegFrame%30==0) Record(BedStage==1?TEXT("outer_door_walking"):TEXT("bed_walking"),Delta);
        if(bAimed && Hit.RefKey==BedTargetRef && Distance2D<190.0)
        {
            Key(EKeys::W,false); bBedWalking=false;
            Record(TEXT("before_normal_use"),Delta);
            BedActionFrame=Frame; Key(EKeys::E,true); bBedKeyHeld=true;
            Record(TEXT("after_normal_use_dispatch"),Delta);
            BedStage=3; return;
        }
        if(BedLegFrame>900)
        {
            if(bBedWalking) Key(EKeys::W,false);
            bBedWalking=false; Record(TEXT("bed_route_timeout"),Delta); Finish();
        }
        return;
    }
    if(BedStage==3)
    {
        if(bBedKeyHeld && Frame>BedActionFrame) { Key(EKeys::E,false); bBedKeyHeld=false; }
        if(Frame<BedActionFrame+5) return;
        if(BedTargetRef==TEXT("Oblivion.esm:0477E7"))
        {
            if(Player->Scene->CurrentCellKey!=TEXT("Atlas:Oblivion.esm:0477C9") || Player->Page!=EParityPage::Play)
            { Record(TEXT("outer_door_use_failed"),Delta); Finish(); return; }
            Record(TEXT("entered_sourced_abandoned_shack"),Delta);
            BedTargetRef=TEXT("Oblivion.esm:0370ED"); BedStage=2; BedLegFrame=0; bBedWalking=false;
            return;
        }
        const FParitySnapshot& S=Player->State()->GetSnapshot();
        if(Player->Page==EParityPage::LevelUp)
        {
            Record(TEXT("pending_level_allocation_open"),Delta);
            if(Mode==TEXT("bed-cancel")) { BedStage=4; BedActionFrame=Frame+1; BedAllocationSubstep=0; return; }
            if(Mode==TEXT("bed-award") || Mode==TEXT("bed-bookchain")) { BedStage=5; BedAllocationPoint=0; BedAllocationSubstep=0; return; }
            if(Mode==TEXT("bed-level3")) { Record(TEXT("level3_allocation_open"),Delta); Finish(); return; }
            Record(TEXT("unexpected_level_allocation_mode"),Delta); Finish(); return;
        }
        if(Mode==TEXT("bed-no-pending") && Player->Page==EParityPage::Play && !S.bLevelUpPending)
        { Record(TEXT("rest_completed_without_pending_level"),Delta); Finish(); return; }
        Record(TEXT("bed_use_result_unexpected"),Delta); Finish(); return;
    }
    if(BedStage==4)
    {
        if(BedAllocationSubstep==0 && Frame==BedActionFrame)
        { Key(EKeys::Equals,true); bBedKeyHeld=true; BedAllocationSubstep=1; Record(TEXT("reversible_trial_allocation_key_down"),Delta); return; }
        if(BedAllocationSubstep==1 && bBedKeyHeld)
        { Key(EKeys::Equals,false); bBedKeyHeld=false; BedAllocationSubstep=2; BedActionFrame=Frame+1; Record(TEXT("reversible_trial_allocation_staged"),Delta); return; }
        if(BedAllocationSubstep==2 && Frame==BedActionFrame)
        { Key(EKeys::Escape,true); bBedKeyHeld=true; BedAllocationSubstep=3; BedActionFrame=Frame; Record(TEXT("cancel_key_down"),Delta); return; }
        if(BedAllocationSubstep==3 && bBedKeyHeld)
        { Key(EKeys::Escape,false); bBedKeyHeld=false; BedAllocationSubstep=4; Record(TEXT("cancel_key_up"),Delta); return; }
        if(BedAllocationSubstep==4 && Frame>=BedActionFrame+5)
        {
            static const int32 Level1Attributes[]={55,40,40,30,30,55,50,50};
            const FParitySnapshot& S=Player->State()->GetSnapshot();
            const bool bCanceled=Player->Page==EParityPage::Play && !S.bRestLevelUpOpen && S.bLevelUpPending &&
                S.Level==1 && HasExactAttributes(S,Level1Attributes) && S.LevelUpAllocations.IsEmpty() &&
                S.LevelingExperiencePool==5101.74169921875f && S.PlayerGold==3 &&
                S.TrainingLevel==1 && S.TrainingLessonsUsedThisLevel==1;
            Record(bCanceled?TEXT("cancel_preserved_pending_state"):TEXT("cancel_state_mismatch"),Delta);
            Finish();
        }
        return;
    }
    if(BedStage==5)
    {
        if(BedAllocationPoint<12)
        {
            const FKey AttributeKey=BedAllocationPoint<4?EKeys::One:(BedAllocationPoint<8?EKeys::Two:EKeys::Six);
            if(BedAllocationSubstep==0) { Key(AttributeKey,true); BedAllocationSubstep=1; return; }
            if(BedAllocationSubstep==1) { Key(AttributeKey,false); BedAllocationSubstep=2; return; }
            if(BedAllocationSubstep==2) { Key(EKeys::Equals,true); BedAllocationSubstep=3; return; }
            if(BedAllocationSubstep==3) { Key(EKeys::Equals,false); BedAllocationSubstep=4; return; }
            BedAllocationSubstep=0; ++BedAllocationPoint;
            if(BedAllocationPoint==4 || BedAllocationPoint==8 || BedAllocationPoint==12) Record(TEXT("allocation_group_complete"),Delta);
            return;
        }
        if(BedAllocationSubstep==0) { Key(EKeys::Enter,true); BedAllocationSubstep=1; Record(TEXT("level_confirm_key_down"),Delta); return; }
        if(BedAllocationSubstep==1) { Key(EKeys::Enter,false); BedAllocationSubstep=2; return; }
        const FParitySnapshot& S=Player->State()->GetSnapshot();
        if(Mode==TEXT("bed-bookchain")) {
            int32 BookSchema=0; TArray<FString> BookKeys; TMap<FString,int32> SkillMap;
            const bool bBookFields=ReadBookKnowledge(S,BookSchema,BookKeys);
            const bool bExpected=bBookChainSourceCaptured && Player->Page==EParityPage::Play &&
                S.Level==4 && !S.bLevelUpPending && !S.bRestLevelUpOpen && S.LevelUpAllocations.IsEmpty() &&
                S.ProgressionStateSchemaVersion==1 && S.LevelingExperiencePool==119.520263671875f &&
                BookSchema==1 && bBookFields && BookKeys==BookChainStartKeys &&
                SnapshotSkillsByKey(S,SkillMap) && IntMapsEqual(SkillMap,BookChainStartSkills) &&
                AttributesMatchBookChainAward(BookChainStartAttributes,S);
            Record(bExpected?TEXT("bookchain_level4_allocation_verified"):TEXT("bookchain_level4_allocation_mismatch"),Delta);
            if(!bExpected) { Finish(); return; }
            BedStage=6; BedSaveSubstep=0; return;
        }
        static const int32 Level2Attributes[]={59,44,40,30,30,59,50,50};
        const bool bExpected=Player->Page==EParityPage::Play && S.Level==2 && S.bLevelUpPending &&
            !S.bRestLevelUpOpen && HasExactAttributes(S,Level2Attributes) &&
            S.LevelingExperiencePool==3101.74169921875f && S.PlayerGold==3 &&
            S.TrainingLevel==2 && S.TrainingLessonsUsedThisLevel==0;
        Record(bExpected?TEXT("level2_allocation_verified"):TEXT("level2_allocation_mismatch"),Delta);
        if(!bExpected) { Finish(); return; }
        BedStage=6; BedSaveSubstep=0; return;
    }
    if(BedStage==6)
    {
        const FKey SaveKeys[]={EKeys::Tab,EKeys::One,EKeys::Two,EKeys::Enter};
        const int32 Action=BedSaveSubstep/2;
        if(Action<UE_ARRAY_COUNT(SaveKeys))
        {
            Key(SaveKeys[Action],(BedSaveSubstep%2)==0);
            ++BedSaveSubstep;
            return;
        }
        if(BedSaveSubstep==UE_ARRAY_COUNT(SaveKeys)*2)
        {
            ++BedSaveSubstep;
            Record(TEXT("ordinary_save_menu_completed"),Delta);
            return;
        }
        if(Player->Page==EParityPage::Play && Player->SelectedSlot==2 && Player->State()->SlotExists(2))
        { Record(TEXT("award_slot_saved"),Delta); Finish(); return; }
        Record(TEXT("award_slot_save_failed"),Delta); Finish(); return;
    }
}

