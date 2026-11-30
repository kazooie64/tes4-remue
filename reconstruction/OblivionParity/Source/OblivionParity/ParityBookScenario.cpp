#include "ParityBookScenario.h"
#include "ParityGame.h"
#include "ParityState.h"
#include "ParityWorld.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"

namespace
{
    using JObject=TSharedPtr<FJsonObject>;
    using JValues=TArray<TSharedPtr<FJsonValue>>;

    JObject Object()
    {
        return MakeShared<FJsonObject>();
    }

    JValues Strings(const TArray<FString>& Values)
    {
        JValues Out;
        for (const FString& Value:Values) Out.Add(MakeShared<FJsonValueString>(Value));
        return Out;
    }

    JValues Skills(const TArray<FParitySkill>& Values)
    {
        JValues Out;
        for (const FParitySkill& Skill:Values)
        {
            JObject Row=Object();
            Row->SetStringField(TEXT("key"),Skill.SkillKey);
            Row->SetNumberField(TEXT("rank"),Skill.Rank);
            Out.Add(MakeShared<FJsonValueObject>(Row.ToSharedRef()));
        }
        return Out;
    }

    void WriteReport(const FString& Path,const JObject& Report,bool bPass)
    {
        Report->SetBoolField(TEXT("pass"),bPass);
        FString Text;
        FJsonSerializer::Serialize(Report.ToSharedRef(),TJsonWriterFactory<>::Create(&Text));
        const bool bSaved=FFileHelper::SaveStringToFile(Text,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        FPlatformMisc::RequestExitWithStatus(false,bSaved?(bPass?0:4):5);
    }

    bool ReadStartProfile(FParitySnapshot& Snapshot,FString& SourcePath,FString& SourceSha,FString& Error)
    {
        const FString Path=FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/warehousebooks-level3-start.json");
        FString Text; JObject Data;
        if (!FFileHelper::LoadFileToString(Text,*Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Data) || !Data.IsValid())
        { Error=TEXT("Could not read the source-backed level-3 book start profile"); return false; }
        double Level=0,XP=0;
        FString SavePath;
        if (!Data->TryGetNumberField(TEXT("level"),Level) || !FMath::IsFinite(Level) || Level!=3 ||
            !Data->TryGetNumberField(TEXT("leveling_experience_pool"),XP) || !FMath::IsFinite(XP) || XP<0 ||
            !Data->TryGetStringField(TEXT("source_save_path"),SavePath) || SavePath.IsEmpty() ||
            !Data->TryGetStringField(TEXT("source_save_sha256"),SourceSha) || SourceSha.Len()!=64)
        {
            Error=TEXT("The source-backed level-3 book start profile is malformed"); return false;
        }
        const TArray<TSharedPtr<FJsonValue>>* SkillRows=nullptr;
        if (!Data->TryGetArrayField(TEXT("skills"),SkillRows) || !SkillRows || SkillRows->Num()!=21)
        { Error=TEXT("The starting skill vector is not the observed 21-skill schema"); return false; }
        Snapshot.Skills.Empty();
        for (const auto& Value:*SkillRows)
        {
            JObject Row=Value->AsObject(); FString Key; double Rank=0;
            if (!Row || !Row->TryGetStringField(TEXT("key"),Key) || !Row->TryGetNumberField(TEXT("rank"),Rank) ||
                !FMath::IsFinite(Rank) || Rank<0 || Rank>100 || Rank!=FMath::FloorToDouble(Rank))
            { Error=TEXT("The starting skill row is malformed"); return false; }
            FParitySkill Skill; Skill.SkillKey=Key; Skill.Rank=int32(Rank); Snapshot.Skills.Add(MoveTemp(Skill));
        }
        const TSharedPtr<FJsonObject>* AttributeObject=nullptr;
        if (!Data->TryGetObjectField(TEXT("attributes"),AttributeObject) || !AttributeObject || !AttributeObject->IsValid())
        { Error=TEXT("The source-backed starting attributes are missing"); return false; }
        static const TCHAR* AttributeNames[]={TEXT("Strength"),TEXT("Intelligence"),TEXT("Willpower"),TEXT("Agility"),
            TEXT("Speed"),TEXT("Endurance"),TEXT("Personality"),TEXT("Luck")};
        Snapshot.Attributes.Empty();
        for (const TCHAR* Name:AttributeNames)
        {
            double Value=0;
            if (!(*AttributeObject)->TryGetNumberField(Name,Value) || !FMath::IsFinite(Value) || Value<0 || Value>100 || Value!=FMath::FloorToDouble(Value))
            { Error=TEXT("A source-backed attribute value is malformed"); return false; }
            Snapshot.Attributes.Add(Name,int32(Value));
        }
        Snapshot.Level=3;
        Snapshot.SkillSchemaVersion=1;
        Snapshot.ProgressionStateSchemaVersion=1;
        Snapshot.LevelingExperiencePool=float(XP);
        Snapshot.LegacyPendingLevelAwards=0;
        Snapshot.bLevelUpPending=false;
        Snapshot.bRestLevelUpOpen=false;
        Snapshot.LevelUpAllocations.Empty();
        Snapshot.BookKnowledgeSchemaVersion=1;
        Snapshot.ReadSkillBookBaseKeys.Empty();
        Snapshot.TrainingStateSchemaVersion=1;
        Snapshot.PlayerGold=0;
        Snapshot.TrainingLevel=3;
        Snapshot.TrainingLessonsUsedThisLevel=0;
        Data->TryGetStringField(TEXT("source_save_path"),SourcePath);
        Data->TryGetStringField(TEXT("source_save_sha256"),SourceSha);
        return Snapshot.Skills.IsValidIndex(6) && Snapshot.Skills[6].SkillKey==TEXT("heavy_armor") &&
            Snapshot.Skills[6].Rank==43 && Snapshot.LevelingExperiencePool==959.926513671875f;
    }

    const FParityTarget* FindTarget(const TArray<FParityTarget>& Targets,const FString& Ref)
    {
        return Targets.FindByPredicate([&](const FParityTarget& Target){return Target.RefKey==Ref;});
    }

    struct FBookPathNode
    {
        int32 GridX=0;
        int32 GridY=0;
        FVector Root=FVector::ZeroVector;
        int32 Previous=INDEX_NONE;
        bool bVisited=false;
    };

    bool CapsuleSweepClear(UWorld& World,AParityPlayer& Player,const FVector& Start,const FVector& End,int32& SweepsTested,int32& SweepsBlocked)
    {
        ++SweepsTested;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(ParityBookReachability));
        Query.AddIgnoredActor(&Player);
        FHitResult Hit;
        const bool bBlocked=World.SweepSingleByChannel(Hit,Start,End,FQuat::Identity,ECC_Pawn,
            FCollisionShape::MakeCapsule(30.f,90.f),Query);
        if (bBlocked) ++SweepsBlocked;
        return !bBlocked;
    }

    bool VerifyCapsuleConnectedPath(AParityPlayer& Player,const FVector& Start,const FVector& Goal,JObject& Report)
    {
        Report=Object();
        Report->SetStringField(TEXT("method"),TEXT("Collision-swept diagnostic path over source-cell upward surfaces; each node requires a clear 30x90 capsule overlap and each 8-neighbor edge requires a clear capsule sweep with vertical change <= sourced CMC step height 44.3 cm. This verifies geometric reachability; it does not claim a natural held-key traversal."));
        Report->SetNumberField(TEXT("capsule_radius_cm"),30);
        Report->SetNumberField(TEXT("capsule_half_height_cm"),90);
        Report->SetNumberField(TEXT("root_clearance_above_support_cm"),2);
        Report->SetNumberField(TEXT("grid_spacing_cm"),25);
        Report->SetNumberField(TEXT("max_step_height_cm"),44.3);
        Report->SetNumberField(TEXT("start_x_cm"),Start.X); Report->SetNumberField(TEXT("start_y_cm"),Start.Y); Report->SetNumberField(TEXT("start_z_cm"),Start.Z);
        Report->SetNumberField(TEXT("goal_x_cm"),Goal.X); Report->SetNumberField(TEXT("goal_y_cm"),Goal.Y); Report->SetNumberField(TEXT("goal_z_cm"),Goal.Z);
        UWorld* World=Player.GetWorld();
        if (!World) { Report->SetStringField(TEXT("error"),TEXT("No world")); return false; }

        FString BoundsJson; JObject Bounds;
        const FString BoundsPath=FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/warehousebooks.json");
        if (!FFileHelper::LoadFileToString(BoundsJson,*BoundsPath) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(BoundsJson),Bounds) || !Bounds.IsValid())
        { Report->SetStringField(TEXT("error"),TEXT("Could not read the pinned source-cell geometry bounds")); return false; }
        const TArray<TSharedPtr<FJsonValue>> *MinValues=nullptr,*MaxValues=nullptr;
        if (!Bounds->TryGetArrayField(TEXT("bounds_min"),MinValues) || !Bounds->TryGetArrayField(TEXT("bounds_max"),MaxValues) ||
            MinValues->Num()<3 || MaxValues->Num()<3)
        { Report->SetStringField(TEXT("error"),TEXT("Source-cell geometry bounds are malformed")); return false; }
        const FVector Min((*MinValues)[0]->AsNumber(),(*MinValues)[1]->AsNumber(),(*MinValues)[2]->AsNumber());
        const FVector Max((*MaxValues)[0]->AsNumber(),(*MaxValues)[1]->AsNumber(),(*MaxValues)[2]->AsNumber());
        const int32 GridSpacing=25;
        const int32 GridWidth=FMath::CeilToInt((Max.X-Min.X)/GridSpacing)+1;
        const int32 GridHeight=FMath::CeilToInt((Max.Y-Min.Y)/GridSpacing)+1;
        TArray<TArray<int32>> Buckets; Buckets.SetNum(GridWidth*GridHeight);
        TArray<FBookPathNode> Nodes; Nodes.Reserve(GridWidth*GridHeight*3);
        int32 UpwardSurfaceHits=0,ClearCapsuleNodes=0,OverlapRejected=0;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(ParityBookReachabilitySurface));
        Query.AddIgnoredActor(&Player);
        for (int32 Y=0;Y<GridHeight;++Y)
        {
            for (int32 X=0;X<GridWidth;++X)
            {
                const float WorldX=float(Min.X+X*GridSpacing),WorldY=float(Min.Y+Y*GridSpacing);
                float TraceStartZ=float(Max.Z+100.f);
                for (int32 Layer=0;Layer<12 && TraceStartZ>Min.Z-50.f;++Layer)
                {
                    FHitResult Floor;
                    const FVector TraceStart(WorldX,WorldY,TraceStartZ);
                    const FVector TraceEnd(WorldX,WorldY,float(Min.Z-100.f));
                    if (!World->LineTraceSingleByChannel(Floor,TraceStart,TraceEnd,ECC_Visibility,Query)) break;
                    TraceStartZ=Floor.ImpactPoint.Z-2.f;
                    if (Floor.ImpactNormal.Z<0.68f) continue;
                    ++UpwardSurfaceHits;
                    const FVector Root=Floor.ImpactPoint+FVector(0,0,92.f);
                    if (World->OverlapBlockingTestByChannel(Root,FQuat::Identity,ECC_Pawn,
                        FCollisionShape::MakeCapsule(30.f,90.f),Query)) { ++OverlapRejected; continue; }
                    ++ClearCapsuleNodes;
                    FBookPathNode Node; Node.GridX=X; Node.GridY=Y; Node.Root=Root;
                    const int32 NodeIndex=Nodes.Add(Node);
                    Buckets[X+GridWidth*Y].Add(NodeIndex);
                }
            }
        }
        Report->SetNumberField(TEXT("geometry_bounds_min_x"),Min.X); Report->SetNumberField(TEXT("geometry_bounds_min_y"),Min.Y);
        Report->SetNumberField(TEXT("geometry_bounds_min_z"),Min.Z); Report->SetNumberField(TEXT("geometry_bounds_max_x"),Max.X);
        Report->SetNumberField(TEXT("geometry_bounds_max_y"),Max.Y); Report->SetNumberField(TEXT("geometry_bounds_max_z"),Max.Z);
        Report->SetNumberField(TEXT("grid_width"),GridWidth); Report->SetNumberField(TEXT("grid_height"),GridHeight);
        Report->SetNumberField(TEXT("grid_nodes"),Nodes.Num()); Report->SetNumberField(TEXT("upward_surface_hits"),UpwardSurfaceHits);
        Report->SetNumberField(TEXT("capsule_clear_nodes"),ClearCapsuleNodes); Report->SetNumberField(TEXT("overlap_rejected_nodes"),OverlapRejected);
        if (Nodes.IsEmpty()) { Report->SetStringField(TEXT("error"),TEXT("No capsule-clear walkable surface nodes were recovered")); return false; }

        int32 StartNode=INDEX_NONE,GoalNode=INDEX_NONE; double StartDistance=TNumericLimits<double>::Max(),GoalDistance=TNumericLimits<double>::Max();
        for (int32 I=0;I<Nodes.Num();++I)
        {
            const double StartD=FVector::DistSquared(Nodes[I].Root,Start);
            if (StartD<StartDistance) { StartDistance=StartD; StartNode=I; }
            const double GoalD=FVector::DistSquared(Nodes[I].Root,Goal);
            if (GoalD<GoalDistance) { GoalDistance=GoalD; GoalNode=I; }
        }
        Report->SetNumberField(TEXT("nearest_start_node_distance_cm"),FMath::Sqrt(StartDistance));
        Report->SetNumberField(TEXT("nearest_goal_node_distance_cm"),FMath::Sqrt(GoalDistance));
        const bool bStartNear=StartNode!=INDEX_NONE && StartDistance<=150.0*150.0;
        const bool bGoalNear=GoalNode!=INDEX_NONE && GoalDistance<=100.0*100.0;
        Report->SetBoolField(TEXT("start_node_found"),bStartNear); Report->SetBoolField(TEXT("goal_node_found"),bGoalNear);
        if (!bStartNear || !bGoalNear) { Report->SetBoolField(TEXT("reachable"),false); return false; }

        int32 SweepsTested=0,SweepsBlocked=0;
        const FVector StartNodeRoot=Nodes[StartNode].Root,GoalNodeRoot=Nodes[GoalNode].Root;
        const bool bStartConnector=CapsuleSweepClear(*World,Player,Start,StartNodeRoot,SweepsTested,SweepsBlocked);
        const bool bGoalConnector=CapsuleSweepClear(*World,Player,GoalNodeRoot,Goal,SweepsTested,SweepsBlocked);
        if (!bStartConnector || !bGoalConnector)
        {
            Report->SetBoolField(TEXT("start_connector_clear"),bStartConnector);
            Report->SetBoolField(TEXT("goal_connector_clear"),bGoalConnector);
            Report->SetNumberField(TEXT("capsule_sweeps_tested"),SweepsTested);
            Report->SetNumberField(TEXT("capsule_sweeps_blocked"),SweepsBlocked);
            Report->SetBoolField(TEXT("reachable"),false); return false;
        }

        TArray<int32> Queue; Queue.Reserve(Nodes.Num());
        Nodes[StartNode].bVisited=true; Queue.Add(StartNode);
        int32 FoundNode=INDEX_NONE;
        const int32 Directions[8][2]={{-1,-1},{-1,0},{-1,1},{0,-1},{0,1},{1,-1},{1,0},{1,1}};
        for (int32 QueueIndex=0;QueueIndex<Queue.Num() && FoundNode==INDEX_NONE;++QueueIndex)
        {
            const int32 Current=Queue[QueueIndex];
            if (Current==GoalNode) { FoundNode=Current; break; }
            const FBookPathNode& From=Nodes[Current];
            for (const auto& Direction:Directions)
            {
                const int32 NX=From.GridX+Direction[0],NY=From.GridY+Direction[1];
                if (NX<0 || NX>=GridWidth || NY<0 || NY>=GridHeight) continue;
                for (const int32 Next:Buckets[NX+GridWidth*NY])
                {
                    if (Nodes[Next].bVisited || FMath::Abs(Nodes[Next].Root.Z-From.Root.Z)>44.3f) continue;
                    if (!CapsuleSweepClear(*World,Player,From.Root,Nodes[Next].Root,SweepsTested,SweepsBlocked)) continue;
                    Nodes[Next].bVisited=true; Nodes[Next].Previous=Current; Queue.Add(Next);
                    if (Next==GoalNode) { FoundNode=Next; break; }
                }
                if (FoundNode!=INDEX_NONE) break;
            }
        }
        Report->SetNumberField(TEXT("capsule_sweeps_tested"),SweepsTested);
        Report->SetNumberField(TEXT("capsule_sweeps_blocked"),SweepsBlocked);
        const bool bReachable=FoundNode!=INDEX_NONE;
        Report->SetBoolField(TEXT("reachable"),bReachable);
        if (!bReachable) return false;

        TArray<int32> ReversePath;
        for (int32 Node=GoalNode;Node!=INDEX_NONE;Node=Nodes[Node].Previous) { ReversePath.Add(Node); if (Node==StartNode) break; }
        JValues PathPoints; double PathLength=0.0; float MinPathZ=MAX_flt,MaxPathZ=-MAX_flt;
        for (int32 I=ReversePath.Num()-1;I>=0;--I)
        {
            const FVector Point=Nodes[ReversePath[I]].Root;
            JObject Row=Object(); Row->SetNumberField(TEXT("x_cm"),Point.X); Row->SetNumberField(TEXT("y_cm"),Point.Y); Row->SetNumberField(TEXT("z_cm"),Point.Z);
            PathPoints.Add(MakeShared<FJsonValueObject>(Row.ToSharedRef()));
            MinPathZ=FMath::Min(MinPathZ,Point.Z); MaxPathZ=FMath::Max(MaxPathZ,Point.Z);
            if (I<ReversePath.Num()-1) PathLength+=FVector::Distance(Point,Nodes[ReversePath[I+1]].Root);
        }
        Report->SetArrayField(TEXT("capsule_swept_path"),PathPoints);
        Report->SetNumberField(TEXT("path_waypoint_count"),ReversePath.Num());
        Report->SetNumberField(TEXT("path_length_cm"),PathLength);
        Report->SetNumberField(TEXT("path_min_z_cm"),MinPathZ); Report->SetNumberField(TEXT("path_max_z_cm"),MaxPathZ);
        Report->SetBoolField(TEXT("start_connector_clear"),true); Report->SetBoolField(TEXT("goal_connector_clear"),true);
        return true;
    }

    bool PlaceAimProbe(AParityPlayer& Player,const FParityTarget& Target,FVector& OutLocation,FRotator& OutRotation,JObject& Diagnostics)
    {
        UWorld* World=Player.GetWorld();
        Diagnostics=Object();
        Diagnostics->SetStringField(TEXT("target_ref"),Target.RefKey);
        Diagnostics->SetStringField(TEXT("target_base"),Target.BaseKey);
        Diagnostics->SetNumberField(TEXT("target_x_cm"),Target.Location.X);
        Diagnostics->SetNumberField(TEXT("target_y_cm"),Target.Location.Y);
        Diagnostics->SetNumberField(TEXT("target_z_cm"),Target.Location.Z);
        Diagnostics->SetNumberField(TEXT("target_radius_cm"),Target.Radius);
        Diagnostics->SetNumberField(TEXT("player_page_at_probe"),int32(Player.Page));
        if (!World) { Diagnostics->SetStringField(TEXT("error"),TEXT("No world")); return false; }
        static const double Radii[]={65.,90.,130.,180.,240.};
        int32 AimHitCount=0;
        int32 ProbeCount=0;
        int32 FloorHitCount=0;
        int32 CapsuleClearCount=0;
        bool bSavedFirst=false;
        TMap<FString,int32> AimHitRefs;
        for (double Radius:Radii)
        {
            for (int32 Direction=0;Direction<16;++Direction)
            {
                ++ProbeCount;
                const double Angle=2.0*PI*double(Direction)/16.0;
                const FVector Offset(float(FMath::Cos(Angle)*Radius),float(FMath::Sin(Angle)*Radius),0.f);
                const FVector XY=Target.Location+Offset;
                FCollisionQueryParams Query(SCENE_QUERY_STAT(ParityBookApproachProbe));
                Query.AddIgnoredActor(&Player);
                FHitResult Floor;
                // Trace from just above the sourced book instead of from the ceiling.
                // WarehouseBooks has stacked stories; a ceiling-down trace can land the
                // probe on an upper floor that occludes the target story below.
                const FVector FloorStart(XY.X,XY.Y,Target.Location.Z+10.f);
                const FVector FloorEnd(XY.X,XY.Y,Target.Location.Z-700.f);
                const bool bFoundFloor=World->LineTraceSingleByChannel(Floor,FloorStart,FloorEnd,ECC_Visibility,Query) &&
                    Floor.ImpactNormal.Z>=0.7f;
                if (bFoundFloor) ++FloorHitCount;
                if (!bFoundFloor) continue;
                const double FloorZ=Floor.ImpactPoint.Z;
                // Leave a small clearance gap above the sampled support surface;
                // an exactly tangent capsule can be reported as an initial overlap.
                const FVector Root=FVector(XY.X,XY.Y,FloorZ+92.0);
                if (!Diagnostics->HasField(TEXT("first_floor_candidate_z_cm")))
                {
                    Diagnostics->SetNumberField(TEXT("first_floor_candidate_z_cm"),FloorZ);
                    Diagnostics->SetNumberField(TEXT("first_floor_candidate_normal_z"),Floor.ImpactNormal.Z);
                    Diagnostics->SetNumberField(TEXT("first_floor_candidate_player_x_cm"),Root.X);
                    Diagnostics->SetNumberField(TEXT("first_floor_candidate_player_y_cm"),Root.Y);
                    Diagnostics->SetNumberField(TEXT("first_floor_candidate_player_z_cm"),Root.Z);
                }
                const bool bCapsuleBlocked=World->OverlapBlockingTestByChannel(
                    Root,FQuat::Identity,ECC_Pawn,FCollisionShape::MakeCapsule(30.f,90.f),Query);
                if (!Diagnostics->HasField(TEXT("first_floor_candidate_capsule_blocked")))
                    Diagnostics->SetBoolField(TEXT("first_floor_candidate_capsule_blocked"),bCapsuleBlocked);
                if (bCapsuleBlocked) continue;
                ++CapsuleClearCount;
                const FVector Eyes=Root+FVector(0,0,60);
                const FVector DirectionToTarget=Target.Location-Eyes;
                if (DirectionToTarget.IsNearlyZero()) continue;
                const FRotator View=DirectionToTarget.Rotation();
                Player.RestorePose(FTransform(FRotator(0,View.Yaw,0),Root));
                if (APlayerController* PC=Cast<APlayerController>(Player.GetController())) PC->SetControlRotation(View);
                FParityTarget Aimed;
                const bool bAnyAim=Player.Aim(Aimed);
                if (bAnyAim) { ++AimHitCount; ++AimHitRefs.FindOrAdd(Aimed.RefKey); }
                FHitResult Blocker;
                FCollisionQueryParams AimQuery(SCENE_QUERY_STAT(ParityBookAimProbeDiagnostics));
                AimQuery.AddIgnoredActor(&Player);
                const bool bBlocked=World->LineTraceSingleByChannel(Blocker,Eyes,Eyes+View.Vector()*250.f,ECC_Visibility,AimQuery);
                if (!bSavedFirst)
                {
                    bSavedFirst=true;
                    Diagnostics->SetNumberField(TEXT("first_probe_radius_cm"),Radius);
                    Diagnostics->SetNumberField(TEXT("first_probe_direction_index"),Direction);
                    Diagnostics->SetNumberField(TEXT("first_probe_floor_z_cm"),FloorZ);
                    Diagnostics->SetNumberField(TEXT("first_probe_floor_normal_z"),Floor.ImpactNormal.Z);
                    Diagnostics->SetBoolField(TEXT("first_probe_capsule_clear"),!bCapsuleBlocked);
                    Diagnostics->SetNumberField(TEXT("first_probe_player_x_cm"),Player.GetActorLocation().X);
                    Diagnostics->SetNumberField(TEXT("first_probe_player_y_cm"),Player.GetActorLocation().Y);
                    Diagnostics->SetNumberField(TEXT("first_probe_player_z_cm"),Player.GetActorLocation().Z);
                    Diagnostics->SetNumberField(TEXT("first_probe_eye_x_cm"),Eyes.X);
                    Diagnostics->SetNumberField(TEXT("first_probe_eye_y_cm"),Eyes.Y);
                    Diagnostics->SetNumberField(TEXT("first_probe_eye_z_cm"),Eyes.Z);
                    Diagnostics->SetBoolField(TEXT("first_probe_any_aim_hit"),bAnyAim);
                    if (bAnyAim) Diagnostics->SetStringField(TEXT("first_probe_aimed_ref"),Aimed.RefKey);
                    Diagnostics->SetBoolField(TEXT("first_probe_blocked"),bBlocked);
                    if (bBlocked)
                    {
                        Diagnostics->SetNumberField(TEXT("first_probe_block_distance_cm"),Blocker.Distance);
                        Diagnostics->SetNumberField(TEXT("first_probe_block_x_cm"),Blocker.ImpactPoint.X);
                        Diagnostics->SetNumberField(TEXT("first_probe_block_y_cm"),Blocker.ImpactPoint.Y);
                        Diagnostics->SetNumberField(TEXT("first_probe_block_z_cm"),Blocker.ImpactPoint.Z);
                        if (Blocker.GetComponent()) Diagnostics->SetStringField(TEXT("first_probe_block_component"),Blocker.GetComponent()->GetName());
                        if (Blocker.GetActor()) Diagnostics->SetStringField(TEXT("first_probe_block_actor"),Blocker.GetActor()->GetName());
                    }
                }
                if (bAnyAim && Aimed.RefKey==Target.RefKey)
                {
                    OutLocation=Root; OutRotation=View;
                    Diagnostics->SetNumberField(TEXT("probe_count"),ProbeCount);
                    Diagnostics->SetNumberField(TEXT("aim_hit_count"),AimHitCount);
                    Diagnostics->SetStringField(TEXT("successful_probe_aimed_ref"),Aimed.RefKey);
                    Diagnostics->SetNumberField(TEXT("successful_probe_root_z_cm"),Root.Z);
                    return true;
                }
            }
        }
        Diagnostics->SetNumberField(TEXT("probe_count"),ProbeCount);
        Diagnostics->SetNumberField(TEXT("walkable_floor_candidate_count"),FloorHitCount);
        Diagnostics->SetNumberField(TEXT("capsule_clear_candidate_count"),CapsuleClearCount);
        Diagnostics->SetNumberField(TEXT("aim_hit_count"),AimHitCount);
        JObject RefCounts=Object();
        for (const auto& Pair:AimHitRefs) RefCounts->SetNumberField(Pair.Key,Pair.Value);
        Diagnostics->SetObjectField(TEXT("aim_hit_ref_counts"),RefCounts.ToSharedRef());
        return false;
    }

    bool StartLevel3Scenario(AParityPlayer& Player,FString& SourcePath,FString& SourceSha,FString& Error)
    {
        UParityState* State=Player.State();
        if (!State || !Player.Scene) { Error=TEXT("Player or sourced world was unavailable"); return false; }
        State->NewGame();
        FParitySnapshot Start=State->GetSnapshot();
        if (!ReadStartProfile(Start,SourcePath,SourceSha,Error)) return false;
        State->RestoreSnapshotAfterRejectedLoad(Start);
        if (!Player.Travel(TEXT("Atlas:Oblivion.esm:029571")))
        { Error=TEXT("Could not enter the authored WarehouseBooks cell through its atlas portal"); return false; }
        return Player.Scene->CurrentCellKey==TEXT("Atlas:Oblivion.esm:029571") && Player.Scene->GetTargets().Num()>0;
    }

    void RunSequence(AParityPlayer& Player,const FString& ReportFile,const FString& Phase)
    {
        const bool bCheckWalkway = Phase == TEXT("books-sequence");
        JObject Report=Object(); Report->SetStringField(TEXT("phase"),Phase);
        Report->SetBoolField(TEXT("walkway_required"), bCheckWalkway);
        UParityState* State=Player.State(); FString SourcePath,SourceSha,Error;
        const bool bStarted=StartLevel3Scenario(Player,SourcePath,SourceSha,Error);
        Report->SetStringField(TEXT("source_start_save"),SourcePath);
        Report->SetStringField(TEXT("source_start_save_sha256"),SourceSha);
        if (!bStarted)
        { Report->SetStringField(TEXT("error"),Error); WriteReport(ReportFile,Report,false); return; }
        const FVector CellPortalArrival=Player.GetActorLocation();
        Report->SetStringField(TEXT("cell_entry_portal_ref"),TEXT("Oblivion.esm:024092"));
        Report->SetNumberField(TEXT("cell_portal_arrival_x_cm"),CellPortalArrival.X);
        Report->SetNumberField(TEXT("cell_portal_arrival_y_cm"),CellPortalArrival.Y);
        Report->SetNumberField(TEXT("cell_portal_arrival_z_cm"),CellPortalArrival.Z);

        const TArray<FParityTarget> Targets=Player.Scene->GetTargets();
        const TCHAR* Refs[]={TEXT("Oblivion.esm:02963A"),TEXT("Oblivion.esm:02963B"),TEXT("Oblivion.esm:02963C"),TEXT("Oblivion.esm:02963D"),TEXT("Oblivion.esm:02963E")};
        const TCHAR* Bases[]={TEXT("Oblivion.esm:024401"),TEXT("Oblivion.esm:024402"),TEXT("Oblivion.esm:024403"),TEXT("Oblivion.esm:024404"),TEXT("Oblivion.esm:024405")};
        JValues Steps;
        bool bAll=true;
        FVector PreviousReachablePoint=CellPortalArrival;
        for (int32 I=0;I<UE_ARRAY_COUNT(Refs);++I)
        {
            JObject Step=Object(); Step->SetStringField(TEXT("ref"),Refs[I]); Step->SetStringField(TEXT("base"),Bases[I]);
            const FParityTarget* Target=FindTarget(Targets,Refs[I]);
            bool bSetup=Target && Target->Action==TEXT("ReadBook") && Target->PromptAction==TEXT("Read") &&
                Target->BookSkillIndex==6 && Target->BaseKey==Bases[I];
            FVector ProbeLocation=FVector::ZeroVector; FRotator ProbeView=FRotator::ZeroRotator;
            JObject AimDiagnostics=Object();
            bSetup=bSetup && PlaceAimProbe(Player,*Target,ProbeLocation,ProbeView,AimDiagnostics);
            JObject Reachability=Object();
            bool bReachable=false;
            if (bCheckWalkway && bSetup && I==0)
            {
                Reachability->SetStringField(TEXT("origin"),TEXT("Authored WarehouseBooks entry portal 024092"));
                bReachable=VerifyCapsuleConnectedPath(Player,CellPortalArrival,ProbeLocation,Reachability);
            }
            else if (bCheckWalkway && bSetup)
            {
                int32 SweepsTested=0,SweepsBlocked=0;
                bReachable=FMath::Abs(ProbeLocation.Z-PreviousReachablePoint.Z)<=44.3f &&
                    CapsuleSweepClear(*Player.GetWorld(),Player,PreviousReachablePoint,ProbeLocation,SweepsTested,SweepsBlocked);
                Reachability->SetStringField(TEXT("method"),TEXT("Direct capsule sweep from the previous source-book interaction point; all points remain on the traced source story floor."));
                Reachability->SetNumberField(TEXT("capsule_radius_cm"),30); Reachability->SetNumberField(TEXT("capsule_half_height_cm"),90);
                Reachability->SetNumberField(TEXT("vertical_delta_cm"),FMath::Abs(ProbeLocation.Z-PreviousReachablePoint.Z));
                Reachability->SetNumberField(TEXT("capsule_sweeps_tested"),SweepsTested);
                Reachability->SetNumberField(TEXT("capsule_sweeps_blocked"),SweepsBlocked);
                Reachability->SetBoolField(TEXT("reachable"),bReachable);
            }
            FParityTarget Aimed;
            const bool bAim=bSetup && Player.Aim(Aimed) && Aimed.RefKey==Refs[I] && Aimed.Action==TEXT("ReadBook");
            const int32 RankBefore=State->GetSnapshot().Skills.IsValidIndex(6)?State->GetSnapshot().Skills[6].Rank:-1;
            const float XPBefore=State->GetSnapshot().LevelingExperiencePool;
            const bool bOpened=bAim && Player.Use() && Player.Page==EParityPage::Book && Player.OpenBookBaseKey==Bases[I];
            bool bClosed=false;
            if (bOpened)
            {
                if (I==0) bClosed=Player.Use() && Player.Page==EParityPage::Play; // E closes the first reading.
                else { Player.Cancel(); bClosed=Player.Page==EParityPage::Play; } // Escape closes later readings.
            }
            const int32 RankAfter=State->GetSnapshot().Skills.IsValidIndex(6)?State->GetSnapshot().Skills[6].Rank:-1;
            const float XPAfter=State->GetSnapshot().LevelingExperiencePool;
            const int32 ExpectedRank=43+I+1;
            const float ExpectedXP=I==0?1241.8963623046875f:I==1?1533.75927734375f:I==2?1835.62841796875f:I==3?2147.61572265625f:2469.83154296875f;
            const bool bExpected=RankAfter==ExpectedRank && XPAfter==ExpectedXP &&
                State->GetSnapshot().bLevelUpPending==(I==4);
            Step->SetBoolField(TEXT("target_loaded_with_source_action"),Target && Target->Action==TEXT("ReadBook") && Target->PromptAction==TEXT("Read"));
            Step->SetObjectField(TEXT("aim_probe_diagnostics"),AimDiagnostics.ToSharedRef());
            if (bCheckWalkway)
            {
                Step->SetObjectField(TEXT("capsule_reachability"),Reachability.ToSharedRef());
                Step->SetBoolField(TEXT("probe_reachable_from_prior_normal_point"),bReachable);
            }
            Step->SetBoolField(TEXT("aim_selected_exact_placed_reference"),bAim);
            Step->SetBoolField(TEXT("normal_use_opened_reader"),bOpened);
            Step->SetBoolField(TEXT("close_applied_once"),bClosed);
            Step->SetNumberField(TEXT("diagnostic_probe_x_cm"),ProbeLocation.X);
            Step->SetNumberField(TEXT("diagnostic_probe_y_cm"),ProbeLocation.Y);
            Step->SetNumberField(TEXT("diagnostic_probe_z_cm"),ProbeLocation.Z);
            Step->SetNumberField(TEXT("view_yaw_degrees"),ProbeView.Yaw);
            Step->SetNumberField(TEXT("view_pitch_degrees"),ProbeView.Pitch);
            Step->SetNumberField(TEXT("heavy_armor_before"),RankBefore);
            Step->SetNumberField(TEXT("heavy_armor_after"),RankAfter);
            Step->SetNumberField(TEXT("xp_before"),XPBefore);
            Step->SetNumberField(TEXT("xp_after"),XPAfter);
            Step->SetBoolField(TEXT("pending_after"),State->GetSnapshot().bLevelUpPending);
            Step->SetBoolField(TEXT("source_prediction_matched"),bExpected);
            Steps.Add(MakeShared<FJsonValueObject>(Step.ToSharedRef()));
            bAll=bAll && bAim && bOpened && bClosed && bExpected && (!bCheckWalkway || bReachable);
            if (!bAll) break;
            PreviousReachablePoint=ProbeLocation;

            if (I==0)
            {
                const int32 DuplicateRank=State->GetSnapshot().Skills[6].Rank;
                const float DuplicateXP=State->GetSnapshot().LevelingExperiencePool;
                const bool bReopened=Player.Aim(Aimed) && Aimed.RefKey==Refs[I] && Player.Use() && Player.Page==EParityPage::Book;
                if (bReopened) Player.Cancel();
                const bool bNoRepeat=bReopened && Player.Page==EParityPage::Play &&
                    State->GetSnapshot().Skills[6].Rank==DuplicateRank && State->GetSnapshot().LevelingExperiencePool==DuplicateXP;
                Step->SetBoolField(TEXT("same_reference_repeat_no_second_award"),bNoRepeat);
                bAll=bAll && bNoRepeat;
                if (!bAll) break;
            }
        }
        Report->SetArrayField(TEXT("steps"),Steps);
        Report->SetNumberField(TEXT("initial_level"),3);
        Report->SetNumberField(TEXT("initial_heavy_armor"),43);
        Report->SetNumberField(TEXT("initial_xp"),959.926513671875);
        Report->SetNumberField(TEXT("level3_threshold"),UParityState::LevelExperienceThresholdForLevel(3));
        Report->SetNumberField(TEXT("player_page_before_sequence"),int32(Player.Page));
        Report->SetNumberField(TEXT("final_level"),State->GetSnapshot().Level);
        Report->SetNumberField(TEXT("final_heavy_armor"),State->GetSnapshot().Skills.IsValidIndex(6)?State->GetSnapshot().Skills[6].Rank:-1);
        Report->SetNumberField(TEXT("final_xp"),State->GetSnapshot().LevelingExperiencePool);
        Report->SetBoolField(TEXT("pending_after_fifth_book"),State->GetSnapshot().bLevelUpPending);
        Report->SetArrayField(TEXT("read_book_base_keys"),Strings(State->GetSnapshot().ReadSkillBookBaseKeys));
        Report->SetBoolField(TEXT("inventory_unchanged_empty"),State->GetSnapshot().Inventory.IsEmpty());
        Report->SetBoolField(TEXT("no_references_collected"),State->GetSnapshot().CollectedRefs.IsEmpty());
        const FString Cell=Player.Scene->CurrentCellKey;
        State->SetPlayer(Cell,FTransform(Player.GetControlRotation(),Player.GetActorLocation()));
        const bool bSaved=State->SaveSlot(1);
        Report->SetBoolField(TEXT("slot1_saved"),bSaved);
        Report->SetStringField(TEXT("save_slot"),FPaths::ProjectSavedDir()/TEXT("SaveGames/OblivionParitySlot1.sav"));
        bAll=bAll && Steps.Num()==5 && State->GetSnapshot().bLevelUpPending && bSaved &&
            State->GetSnapshot().Skills[6].Rank==48 && State->GetSnapshot().ReadSkillBookBaseKeys.Num()==5;
        WriteReport(ReportFile,Report,bAll);
    }

    void RunReload(AParityPlayer& Player,const FString& ReportFile)
    {
        JObject Report=Object(); Report->SetStringField(TEXT("phase"),TEXT("books-reload"));
        UParityState* State=Player.State();
        Player.OpenPage(EParityPage::Title);
        const bool bLoadMenu=Player.SelectTitleOption(3) && Player.Confirm() && Player.Page==EParityPage::TitleLoad;
        const bool bSelected=bLoadMenu && Player.SelectSlot(1);
        const bool bDialog=bSelected && Player.Confirm() && Player.Page==EParityPage::TitleLoadConfirm;
        const bool bLoaded=bDialog && Player.Confirm() && Player.Page==EParityPage::Play && Player.LoadedSlot==1;
        const FParitySnapshot Loaded=State->GetSnapshot();
        const int32 Rank=Loaded.Skills.IsValidIndex(6)?Loaded.Skills[6].Rank:-1;
        const float XP=Loaded.LevelingExperiencePool;
        const TArray<FString> Keys=Loaded.ReadSkillBookBaseKeys;
        const bool bDuplicateControlAvailable=Keys.Contains(TEXT("Oblivion.esm:024402"));
        bool bAwarded=true;
        const bool bDuplicateAccepted=bDuplicateControlAvailable && State->RecordSkillBookRead(TEXT("Oblivion.esm:024402"),6,bAwarded);
        const bool bCrossRefNoAward=bDuplicateControlAvailable && bDuplicateAccepted && !bAwarded && State->GetSnapshot().Skills[6].Rank==Rank &&
            State->GetSnapshot().LevelingExperiencePool==XP && State->GetSnapshot().ReadSkillBookBaseKeys==Keys;
        const bool bPass=bLoaded && Loaded.PlayerCell==TEXT("Atlas:Oblivion.esm:029571") && Loaded.Level==3 && Rank==48 &&
            XP==2469.83154296875f && Loaded.bLevelUpPending && Keys.Num()==5 && bCrossRefNoAward;
        Report->SetBoolField(TEXT("ordinary_title_load_confirmed"),bLoaded);
        Report->SetNumberField(TEXT("loaded_level_before_duplicate_control"),Loaded.Level);
        Report->SetNumberField(TEXT("loaded_heavy_armor_before_duplicate_control"),Rank);
        Report->SetNumberField(TEXT("loaded_xp_before_duplicate_control"),XP);
        Report->SetBoolField(TEXT("loaded_pending_before_duplicate_control"),Loaded.bLevelUpPending);
        Report->SetStringField(TEXT("player_cell"),State->GetSnapshot().PlayerCell);
        Report->SetNumberField(TEXT("level"),State->GetSnapshot().Level);
        Report->SetNumberField(TEXT("heavy_armor"),Rank);
        Report->SetNumberField(TEXT("leveling_experience_pool"),XP);
        Report->SetNumberField(TEXT("level3_threshold"),UParityState::LevelExperienceThresholdForLevel(3));
        Report->SetBoolField(TEXT("pending_after_fresh_load"),State->GetSnapshot().bLevelUpPending);
        Report->SetArrayField(TEXT("read_book_base_keys"),Strings(Keys));
        Report->SetBoolField(TEXT("same_base_distinct_ref_control_no_award"),bCrossRefNoAward);
        Report->SetBoolField(TEXT("same_base_distinct_ref_control_available"),bDuplicateControlAvailable);
        Report->SetStringField(TEXT("distinct_ref_control_source"),TEXT("Oblivion.esm:181CFC shares base Oblivion.esm:024402 according to the stock paired-read receipt; this process exercises base-key dedupe directly."));
        Report->SetBoolField(TEXT("pass"),bPass);
        WriteReport(ReportFile,Report,bPass);
    }
}

void RunParityBookScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile)
{
    if (Phase==TEXT("books-sequence") || Phase==TEXT("books-shelf")) RunSequence(Player,ReportFile,Phase);
    else if (Phase==TEXT("books-reload")) RunReload(Player,ReportFile);
    else
    {
        JObject Report=Object(); Report->SetStringField(TEXT("phase"),Phase);
        Report->SetStringField(TEXT("error"),TEXT("Unknown book scenario phase"));
        WriteReport(ReportFile,Report,false);
    }
}
