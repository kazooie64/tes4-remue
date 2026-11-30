#include "AloysPackageModel.h"
#include "ParityGame.h"
#include "ParityState.h"
#include "ParityTerrain.h"
#include "ParityWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TimerManager.h"

namespace
{
constexpr double TESUnitsToCentimeters = 1.42875;
const FString AloysRef = TEXT("Oblivion.esm:031868");
const FString AloysBase = TEXT("Oblivion.esm:031867");
const FString MarkerRef = TEXT("Oblivion.esm:031544");
const FString MainQuest = TEXT("Oblivion.esm:03155C");
const FString SideQuest = TEXT("Oblivion.esm:007B2E");
const FString TamrielWorldspace = TEXT("Oblivion.esm:00003C");

bool ParseJson(const FString& Text, TSharedPtr<FJsonObject>& Out)
{
    return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out) && Out.IsValid();
}

bool ReadTESPosition(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FVector& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
    if (!Object.IsValid() || !Object->TryGetArrayField(Field, Values) || !Values || Values->Num() < 3) return false;
    double XYZ[3] = {};
    for (int32 I = 0; I < 3; ++I)
        if (!(*Values)[I].IsValid() || !(*Values)[I]->TryGetNumber(XYZ[I]) || !FMath::IsFinite(XYZ[I])) return false;
    Out = FVector(XYZ[0], XYZ[1], XYZ[2]);
    return true;
}

FString GeoCellKey(const FString& Worldspace, const FString& SourceCell, const FIntPoint& Grid)
{
    return FString::Printf(TEXT("%s:%s:[%d,%d]"), *Worldspace, *SourceCell, Grid.X, Grid.Y);
}

bool ParseClock(const FString& Text, int32& OutMinute)
{
    TArray<FString> Pieces;
    if (!Text.ParseIntoArray(Pieces, TEXT(":")) || Pieces.Num() != 2) return false;
    const int32 H = FCString::Atoi(*Pieces[0]);
    const int32 M = FCString::Atoi(*Pieces[1]);
    if (H < 0 || H > 23 || M < 0 || M > 59) return false;
    OutMinute = H * 60 + M;
    return true;
}

bool FindStockFallbackCase(int32 FinStage, const FString& Time, TArray<int32>& OutDraws, FString& OutSelectedForm)
{
    const FString Path = FPaths::ProjectContentDir() / TEXT("ParityData/AloysFallbackComparison.json");
    FString Text;
    TSharedPtr<FJsonObject> Root;
    if (!FFileHelper::LoadFileToString(Text, *Path) || !ParseJson(Text, Root)) return false;
    const TArray<TSharedPtr<FJsonValue>>* Cases = nullptr;
    if (!Root->TryGetArrayField(TEXT("cases"), Cases) || !Cases) return false;
    for (const TSharedPtr<FJsonValue>& Value : *Cases)
    {
        const TSharedPtr<FJsonObject> Case = Value.IsValid() ? Value->AsObject() : nullptr;
        if (!Case.IsValid() || int32(Case->GetNumberField(TEXT("fin_stage"))) != FinStage ||
            Case->GetStringField(TEXT("time")) != Time) continue;
        const TArray<TSharedPtr<FJsonValue>>* Draws = nullptr;
        if (!Case->TryGetArrayField(TEXT("evaluator_draws"), Draws) || !Draws || Draws->IsEmpty()) return false;
        OutDraws.Reset();
        for (const TSharedPtr<FJsonValue>& Draw : *Draws)
        {
            double Number = 0.0;
            if (!Draw.IsValid() || !Draw->TryGetNumber(Number) || Number < 1.0 || Number > 100.0 ||
                Number != FMath::FloorToDouble(Number)) return false;
            OutDraws.Add(int32(Number));
        }
        return Case->TryGetStringField(TEXT("selected"), OutSelectedForm);
    }
    return false;
}

TSharedPtr<FJsonObject> DecisionToJson(const FAloysPackageDecision& Decision)
{
    TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("form"), Decision.Form);
    Row->SetStringField(TEXT("plugin"), Decision.Plugin);
    Row->SetStringField(TEXT("kind"), Decision.Kind);
    Row->SetNumberField(TEXT("link_ordinal"), Decision.LinkOrdinal);
    Row->SetBoolField(TEXT("schedule_active"), Decision.bScheduleActive);
    Row->SetBoolField(TEXT("conditions_pass"), Decision.bConditionsPass);
    Row->SetBoolField(TEXT("eligible"), Decision.bEligible);
    Row->SetArrayField(TEXT("conditions"), Decision.ConditionResults);
    return Row;
}

TSharedPtr<FJsonObject> EvaluateToJson(const FAloysModelResult& Result)
{
    TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
    Object->SetBoolField(TEXT("valid"), Result.bValid);
    Object->SetStringField(TEXT("error"), Result.Error);
    Object->SetStringField(TEXT("selected_form"), Result.SelectedForm);
    Object->SetStringField(TEXT("selected_plugin"), Result.SelectedPlugin);
    Object->SetStringField(TEXT("selected_kind"), Result.SelectedKind);
    Object->SetNumberField(TEXT("evaluated_count"), Result.EvaluatedCount);
    Object->SetNumberField(TEXT("random_draws_consumed"), Result.RandomDrawsConsumed);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FAloysPackageDecision& Decision : Result.Decisions)
        Rows.Add(MakeShared<FJsonValueObject>(DecisionToJson(Decision)));
    Object->SetArrayField(TEXT("package_evaluations"), Rows);
    return Object;
}

FString ActorTag(const FString& Key, const FString& Value)
{
    return Key + TEXT(":") + Value;
}

AActor* SpawnOpaqueSourceReference(UWorld* World, const FString& Ref, const FString& Base,
                                   const FString& StorageCell, const FString& Worldspace,
                                   const FIntPoint& Grid, const FVector& Location)
{
    if (!World || !FMath::IsFinite(Location.X) || !FMath::IsFinite(Location.Y) || !FMath::IsFinite(Location.Z)) return nullptr;
    AActor* Actor = World->SpawnActor<AActor>();
    if (!Actor) return nullptr;
    USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("SourceReferenceRoot"));
    if (!Root) { Actor->Destroy(); return nullptr; }
    Actor->SetRootComponent(Root);
    Root->RegisterComponent();
    Actor->SetActorLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
    Actor->Tags.Add(FName(*ActorTag(TEXT("SourceRef"), Ref)));
    Actor->Tags.Add(FName(*ActorTag(TEXT("SourceBase"), Base)));
    Actor->Tags.Add(FName(*ActorTag(TEXT("SourceStorageParent"), StorageCell)));
    Actor->Tags.Add(FName(*ActorTag(TEXT("SourceWorldspace"), Worldspace)));
    Actor->Tags.Add(FName(*FString::Printf(TEXT("LiveGeoGrid:%d,%d"), Grid.X, Grid.Y)));
    return Actor;
}

FString ActiveAloysPackage(const FParitySnapshot& Snapshot)
{
    for (const FParityNPC& NPC : Snapshot.NPCs)
        if (NPC.RefKey == AloysRef) return NPC.ActivePackageKey;
    return FString();
}

void SetVectorArrayField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, const FVector& Vector)
{
    TArray<TSharedPtr<FJsonValue>> Values;
    Values.Add(MakeShared<FJsonValueNumber>(Vector.X));
    Values.Add(MakeShared<FJsonValueNumber>(Vector.Y));
    Values.Add(MakeShared<FJsonValueNumber>(Vector.Z));
    Object->SetArrayField(Field, Values);
}

bool PlacePlayerAtAloysDistance(AParityPlayer* Player, AActor* Actor, UParityState* State,
                                double TargetDistanceTES, double& OutDistanceTES)
{
    if (!Player || !Actor || !State || !FMath::IsFinite(TargetDistanceTES) || TargetDistanceTES <= 0.0) return false;
    const double WorldDistance = TargetDistanceTES * TESUnitsToCentimeters;
    constexpr double VerticalOffsetCm = 90.0;
    if (WorldDistance <= VerticalOffsetCm) return false;
    const double HorizontalOffset = FMath::Sqrt(WorldDistance * WorldDistance - VerticalOffsetCm * VerticalOffsetCm);
    const FVector Position = Actor->GetActorLocation() + FVector(HorizontalOffset, 0.0, VerticalOffsetCm);
    Player->RestorePose(FTransform(Player->GetActorRotation(), Position));
    if (UCharacterMovementComponent* Movement = Player->GetCharacterMovement()) Movement->SetMovementMode(MOVE_None);
    State->SetPlayer(TEXT("TamrielLandscape"), FTransform(Player->GetActorRotation(), Player->GetActorLocation()));
    OutDistanceTES = FVector::Dist(Actor->GetActorLocation(), Player->GetActorLocation()) / TESUnitsToCentimeters;
    return FMath::IsFinite(OutDistanceTES) && FMath::Abs(OutDistanceTES - TargetDistanceTES) < 0.005;
}

bool FindPackage(const TSharedPtr<FJsonObject>& Root, const TFunctionRef<bool(const TSharedPtr<FJsonObject>&)>& Predicate,
                 FString& OutForm, TSharedPtr<FJsonObject>& OutPackage)
{
    const TArray<TSharedPtr<FJsonValue>>* Packages = nullptr;
    if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("packages"), Packages) || !Packages) return false;
    for (const TSharedPtr<FJsonValue>& Value : *Packages)
    {
        const TSharedPtr<FJsonObject> Package = Value.IsValid() ? Value->AsObject() : nullptr;
        if (!Package.IsValid() || !Predicate(Package)) continue;
        OutPackage = Package;
        OutForm = Package->GetStringField(TEXT("form"));
        return true;
    }
    return false;
}

bool PackageHasCondition(const TSharedPtr<FJsonObject>& Package, const FString& Function,
                         const FString& ParamForm, const FString& Op, double Threshold)
{
    const TArray<TSharedPtr<FJsonValue>>* Conditions = nullptr;
    if (!Package.IsValid() || !Package->TryGetArrayField(TEXT("conditions"), Conditions) || !Conditions) return false;
    for (const TSharedPtr<FJsonValue>& Value : *Conditions)
    {
        const TSharedPtr<FJsonObject> Condition = Value.IsValid() ? Value->AsObject() : nullptr;
        if (Condition.IsValid() && Condition->GetStringField(TEXT("function")) == Function &&
            Condition->GetStringField(TEXT("op")) == Op &&
            FMath::IsNearlyEqual(Condition->GetNumberField(TEXT("threshold")), Threshold) &&
            Condition->GetStringField(TEXT("param1_form")) == ParamForm) return true;
    }
    return false;
}

void SaveAndExit(const TSharedPtr<FJsonObject>& Report, const FString& ReportFile)
{
    FString Output;
    const bool bSerialized = FJsonSerializer::Serialize(Report.ToSharedRef(), TJsonWriterFactory<>::Create(&Output));
    const bool bSaved = bSerialized && FFileHelper::SaveStringToFile(Output, *ReportFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    FPlatformMisc::RequestExitWithStatus(false, bSaved && Report->GetBoolField(TEXT("passed")) ? 0 : 2);
}
}

bool AParityWorld::AddAloysScheduleReferences()
{
    if (!Terrain || CurrentWorldspaceKey != TamrielWorldspace)
    { AloysPackageDataError = TEXT("tamriel_terrain_or_worldspace_unavailable"); return false; }
    const FString DataPath = FPaths::ProjectContentDir() / TEXT("ParityData/AloysPackages.json");
    TSharedPtr<FJsonObject> Root;
    FString Error;
    if (!FAloysPackageModel::Load(DataPath, Root, Error)) { AloysPackageDataError = Error; return false; }
    TArray<double> DistanceThresholds;
    const TArray<TSharedPtr<FJsonValue>>* PackageRows = nullptr;
    if (!Root->TryGetArrayField(TEXT("packages"), PackageRows) || !PackageRows)
    { AloysPackageDataError = TEXT("package_rows_missing_after_validation"); return false; }
    for (const TSharedPtr<FJsonValue>& PackageValue : *PackageRows)
    {
        const TSharedPtr<FJsonObject> Package = PackageValue.IsValid() ? PackageValue->AsObject() : nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Conditions = nullptr;
        if (!Package.IsValid() || !Package->TryGetArrayField(TEXT("conditions"), Conditions) || !Conditions) continue;
        for (const TSharedPtr<FJsonValue>& ConditionValue : *Conditions)
        {
            const TSharedPtr<FJsonObject> Condition = ConditionValue.IsValid() ? ConditionValue->AsObject() : nullptr;
            if (!Condition.IsValid() || Condition->GetStringField(TEXT("function")) != TEXT("GetDistance")) continue;
            double Threshold = 0.0;
            if (!Condition->TryGetNumberField(TEXT("threshold"), Threshold) || !FMath::IsFinite(Threshold))
            { AloysPackageDataError = TEXT("distance_threshold_invalid"); return false; }
            DistanceThresholds.AddUnique(Threshold);
        }
    }
    DistanceThresholds.Sort();
    const TSharedPtr<FJsonObject> Source = Root->GetObjectField(TEXT("source"));
    const TSharedPtr<FJsonObject> ActorData = Source->GetObjectField(TEXT("placed_actor"));
    const TSharedPtr<FJsonObject> MarkerData = Source->GetObjectField(TEXT("same_cell_reference"));
    const FString Worldspace = Source->GetStringField(TEXT("worldspace"));
    const FString GeographicCell = Source->GetStringField(TEXT("geographic_cell"));
    const FString ActorStorageCell = ActorData->GetStringField(TEXT("storage_parent_cell"));
    const FString MarkerStorageCell = MarkerData->GetStringField(TEXT("storage_parent_cell"));
    const FString ActorPlugin = ActorData->GetStringField(TEXT("plugin"));
    const FString MarkerPlugin = MarkerData->GetStringField(TEXT("plugin"));
    if (ActorData->GetStringField(TEXT("ref")) != AloysRef || ActorData->GetStringField(TEXT("base")) != AloysBase ||
        ActorPlugin != TEXT("Oblivion.esm") || MarkerData->GetStringField(TEXT("ref")) != MarkerRef ||
        MarkerPlugin != TEXT("AltarESPMain.esp") || GeographicCell != TEXT("Oblivion.esm:00607A") ||
        Worldspace != TamrielWorldspace || ActorStorageCell != TEXT("Oblivion.esm:023777") ||
        MarkerStorageCell != TEXT("Oblivion.esm:023777"))
    { AloysPackageDataError = TEXT("source_reference_identity_or_geography_mismatch"); return false; }
    const TArray<TSharedPtr<FJsonValue>>* GridValues = nullptr;
    if (!Source->TryGetArrayField(TEXT("geographic_grid"), GridValues) || !GridValues || GridValues->Num() != 2)
    { AloysPackageDataError = TEXT("source_geographic_grid_missing"); return false; }
    const FIntPoint ExpectedGrid(int32((*GridValues)[0]->AsNumber()), int32((*GridValues)[1]->AsNumber()));
    FVector ActorTES, MarkerTES;
    if (!ReadTESPosition(ActorData, TEXT("transform_tes"), ActorTES) ||
        !ReadTESPosition(MarkerData, TEXT("transform_tes"), MarkerTES))
    { AloysPackageDataError = TEXT("source_reference_transform_invalid"); return false; }
    const FVector ActorWorld = Terrain->TESPositionToWorld(ActorTES);
    const FVector MarkerWorld = Terrain->TESPositionToWorld(MarkerTES);
    FIntPoint ActorGrid, MarkerGrid;
    if (!Terrain->WorldPositionToGrid(ActorWorld, ActorGrid) || !Terrain->WorldPositionToGrid(MarkerWorld, MarkerGrid) ||
        ActorGrid != ExpectedGrid || MarkerGrid != ExpectedGrid)
    { AloysPackageDataError = TEXT("source_reference_grid_validation_failed"); return false; }

    AloysActor = SpawnOpaqueSourceReference(GetWorld(), AloysRef, AloysBase, ActorStorageCell, Worldspace, ActorGrid, ActorWorld);
    AloysMarker = SpawnOpaqueSourceReference(GetWorld(), MarkerRef, TEXT("Oblivion.esm:000000"), MarkerStorageCell,
                                               Worldspace, MarkerGrid, MarkerWorld);
    if (!AloysActor || !AloysMarker)
    {
        if (AloysActor) AloysActor->Destroy();
        if (AloysMarker) AloysMarker->Destroy();
        AloysActor = nullptr;
        AloysMarker = nullptr;
        AloysPackageDataError = TEXT("source_reference_actor_spawn_failure");
        return false;
    }
    UParityState* State = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
    if (!State) { AloysPackageDataError = TEXT("state_subsystem_missing"); return false; }
    const TArray<FParityNPC>& ExistingNPCs = State->GetSnapshot().NPCs;
    for (const FParityNPC& Existing : ExistingNPCs)
    {
        if (Existing.RefKey != AloysRef) continue;
        if (!Existing.BaseKey.IsEmpty() && Existing.BaseKey != AloysBase)
        { AloysPackageDataError = TEXT("saved_actor_base_key_mismatch"); return false; }
        if (!Existing.Cell.IsEmpty() && !Existing.Transform.IsValid())
        { AloysPackageDataError = TEXT("saved_actor_transform_invalid"); return false; }
        if (Existing.Transform.IsValid() && !Existing.Transform.ContainsNaN())
            AloysActor->SetActorTransform(Existing.Transform, false, nullptr, ETeleportType::TeleportPhysics);
        break;
    }
    bAloysRuntimeEnabled = true;
    bAloysPackageDataReady = true;
    AloysPackageSource = Root;
    AloysDistanceThresholds = MoveTemp(DistanceThresholds);
    AloysPackageDataError.Empty();
    AloysEvaluationSamples.Empty();
    LastAloysMinute = -1;
    LastAloysWeekday = -1;
    LastAloysQuestStages.Reset();
    LastAloysActorCell.Empty();
    LastAloysMarkerCell.Empty();
    LastAloysPlayerCell.Empty();
    LastAloysDistanceTES = -1.0;
    if (!CaptureAloysActor())
    {
        bAloysRuntimeEnabled = false;
        bAloysPackageDataReady = false;
        AloysPackageSource.Reset();
        AloysDistanceThresholds.Empty();
        AloysPackageDataError = TEXT("actor_state_capture_failed");
        return false;
    }
    // A saved active package is already a state value. Seed the reevaluation
    // inputs from that same loaded snapshot so the first Tick does not invent a
    // new random selection merely because this world instance was recreated.
    // A later quest, cell, schedule, or distance-threshold change still runs the
    // ordinary evaluator. New records with no active package remain unseeded.
    const FParitySnapshot LoadedSnapshot = State->GetSnapshot();
    const FParityNPC* SavedPackage = LoadedSnapshot.NPCs.FindByPredicate(
        [](const FParityNPC& NPC) { return NPC.RefKey == AloysRef && !NPC.ActivePackageKey.IsEmpty(); });
    APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
    AParityPlayer* Player = PC ? Cast<AParityPlayer>(PC->GetPawn()) : nullptr;
    FIntPoint RestoredActorGrid, RestoredMarkerGrid;
    if (SavedPackage && Player && Terrain &&
        Terrain->WorldPositionToGrid(AloysActor->GetActorLocation(), RestoredActorGrid) &&
        Terrain->WorldPositionToGrid(AloysMarker->GetActorLocation(), RestoredMarkerGrid))
    {
        LastAloysMinute = LoadedSnapshot.GameMinuteOfDay;
        LastAloysWeekday = LoadedSnapshot.GameWeekday;
        LastAloysQuestStages = LoadedSnapshot.QuestStages;
        LastAloysScheduleActivity = FAloysPackageModel::ScheduleActivity(AloysPackageSource,
            LoadedSnapshot.GameMinuteOfDay, LoadedSnapshot.GameWeekday);
        LastAloysActorCell = GeoCellKey(TamrielWorldspace, TEXT("Oblivion.esm:00607A"), RestoredActorGrid);
        LastAloysMarkerCell = GeoCellKey(TamrielWorldspace, TEXT("Oblivion.esm:00607A"), RestoredMarkerGrid);
        LastAloysPlayerCell = LoadedSnapshot.PlayerCell;
        const FVector LoadedPlayerPosition = LoadedSnapshot.PlayerCell == CurrentCellKey && LoadedSnapshot.PlayerTransform.IsValid()
            ? LoadedSnapshot.PlayerTransform.GetLocation() : Player->GetActorLocation();
        LastAloysDistanceTES = FVector::Dist(AloysActor->GetActorLocation(), LoadedPlayerPosition) / TESUnitsToCentimeters;
    }
    return true;
}

bool AParityWorld::CaptureAloysActor()
{
    if (!AloysActor) return true;
    UParityState* State = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
    if (!State || !Terrain || !IsValid(AloysActor) || AloysActor->IsActorBeingDestroyed()) return false;
    FIntPoint Grid;
    if (!Terrain->WorldPositionToGrid(AloysActor->GetActorLocation(), Grid)) return false;
    FParityNPC Record;
    for (const FParityNPC& Existing : State->GetSnapshot().NPCs)
        if (Existing.RefKey == AloysRef) { Record = Existing; break; }
    Record.RefKey = AloysRef;
    Record.BaseKey = AloysBase;
    Record.Cell = GeoCellKey(TamrielWorldspace, TEXT("Oblivion.esm:00607A"), Grid);
    Record.Transform = AloysActor->GetActorTransform();
    if (!Record.Transform.IsValid() || Record.Transform.ContainsNaN()) return false;
    return State->SetNPC(Record);
}

bool AParityWorld::EvaluateAloysSchedule(const FString& EventName)
{
    if (!bAloysRuntimeEnabled || !bAloysPackageDataReady || !AloysPackageSource.IsValid() || !Terrain || !AloysActor || !AloysMarker) return false;
    UParityState* State = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
    APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
    AParityPlayer* Player = PC ? Cast<AParityPlayer>(PC->GetPawn()) : nullptr;
    if (!State || !Player) return false;
    FIntPoint ActorGrid, MarkerGrid;
    if (!Terrain->WorldPositionToGrid(AloysActor->GetActorLocation(), ActorGrid) ||
        !Terrain->WorldPositionToGrid(AloysMarker->GetActorLocation(), MarkerGrid)) return false;
    FAloysModelInput Input;
    const FParitySnapshot Snapshot = State->GetSnapshot();
    Input.MinuteOfDay = Snapshot.GameMinuteOfDay;
    Input.Weekday = Snapshot.GameWeekday;
    Input.QuestStages = Snapshot.QuestStages;
    Input.ActorCellKey = GeoCellKey(TamrielWorldspace, TEXT("Oblivion.esm:00607A"), ActorGrid);
    Input.SameCellReferenceCellKey = GeoCellKey(TamrielWorldspace, TEXT("Oblivion.esm:00607A"), MarkerGrid);
    Input.bSameCell = ActorGrid == MarkerGrid;
    Input.DistanceArgumentTES = FVector::Dist(AloysActor->GetActorLocation(), Player->GetActorLocation()) / TESUnitsToCentimeters;
    Input.CandidateRandomSeed = FMath::Rand(); // The stock RNG is not reconstructed.
    const bool bUsedRecordedRandomDraws = bUseRecordedAloysDrawsAtNextEvaluation;
    const TArray<int32> RecordedDraws = PendingAloysRecordedDraws;
    if (bUsedRecordedRandomDraws)
    {
        Input.bRequireRecordedRandomDraws = true;
        Input.RecordedRandomDraws = RecordedDraws;
        bUseRecordedAloysDrawsAtNextEvaluation = false;
        PendingAloysRecordedDraws.Reset();
    }
    const FAloysModelResult Result = FAloysPackageModel::Evaluate(AloysPackageSource, Input);
    if (!Result.bValid || Result.SelectedForm.IsEmpty()) return false;

    FParityNPC Record;
    for (const FParityNPC& Existing : State->GetSnapshot().NPCs)
        if (Existing.RefKey == AloysRef) { Record = Existing; break; }
    Record.RefKey = AloysRef;
    Record.BaseKey = AloysBase;
    Record.Cell = GeoCellKey(TamrielWorldspace, TEXT("Oblivion.esm:00607A"), ActorGrid);
    Record.Transform = AloysActor->GetActorTransform();
    Record.ActivePackageKey = Result.SelectedForm;
    if (!State->SetNPC(Record)) return false;
    State->MarkScheduleEvaluation();
    LastAloysMinute = Snapshot.GameMinuteOfDay;
    LastAloysWeekday = Snapshot.GameWeekday;
    LastAloysQuestStages = Snapshot.QuestStages;
    LastAloysScheduleActivity = FAloysPackageModel::ScheduleActivity(AloysPackageSource,
        Snapshot.GameMinuteOfDay, Snapshot.GameWeekday);
    LastAloysActorCell = GeoCellKey(TamrielWorldspace, TEXT("Oblivion.esm:00607A"), ActorGrid);
    LastAloysMarkerCell = GeoCellKey(TamrielWorldspace, TEXT("Oblivion.esm:00607A"), MarkerGrid);
    LastAloysPlayerCell = Snapshot.PlayerCell;
    LastAloysDistanceTES = Input.DistanceArgumentTES;
    if (bCollectAloysEvaluationSamples && AloysEvaluationSamples.Num() < 128)
    {
        FAloysEvaluationSample Sample;
        Sample.Trigger = EventName;
        Sample.Weekday = Snapshot.GameWeekday;
        Sample.MinuteOfDay = Snapshot.GameMinuteOfDay;
        Sample.WorldSeconds = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.f;
        Sample.PackageForm = Result.SelectedForm;
        Sample.bUsedRecordedRandomDraws = bUsedRecordedRandomDraws;
        Sample.RandomDrawsConsumed = Result.RandomDrawsConsumed;
        if (bUsedRecordedRandomDraws) Sample.RecordedRandomDraws = RecordedDraws;
        Sample.DistanceArgumentTES = Input.DistanceArgumentTES;
        AloysEvaluationSamples.Add(MoveTemp(Sample));
    }
    return true;
}

void AParityWorld::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    UParityState* State = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
    if (!State) return;
    UWorld* World = GetWorld();
    APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
    AParityPlayer* Player = PC ? Cast<AParityPlayer>(PC->GetPawn()) : nullptr;
    const bool bTitleFlow = Player && (Player->Page == EParityPage::Title ||
        Player->Page == EParityPage::TitleLoad || Player->Page == EParityPage::TitleLoadConfirm);
    // The current project has no pause call in its in-game menu lifecycle. Use world pause
    // state itself for real pauses; title screens have no active gameplay clock to advance.
    if (Player && !bTitleFlow && World && !World->IsPaused())
        State->AdvanceGameClock(DeltaSeconds, 30.f); // Stock TimeScale was 30 in the typed global readback.
    if (!bAloysRuntimeEnabled) return;
    if (!Player || !AloysActor || !AloysMarker || CurrentCellKey != TEXT("TamrielLandscape")) return;
    const FParitySnapshot& Snapshot = State->GetSnapshot();
    const double DistanceTES = FVector::Dist(AloysActor->GetActorLocation(), Player->GetActorLocation()) / TESUnitsToCentimeters;
    bool bDistanceCrossed = false;
    if (LastAloysDistanceTES >= 0.0)
    {
        for (const double Threshold : AloysDistanceThresholds)
            bDistanceCrossed |= (LastAloysDistanceTES < Threshold && DistanceTES >= Threshold) ||
                                (LastAloysDistanceTES >= Threshold && DistanceTES < Threshold);
    }
    FIntPoint ActorGrid, MarkerGrid;
    const bool bGridsValid = Terrain->WorldPositionToGrid(AloysActor->GetActorLocation(), ActorGrid) &&
                             Terrain->WorldPositionToGrid(AloysMarker->GetActorLocation(), MarkerGrid);
    const FString ActorCell = bGridsValid ? GeoCellKey(TamrielWorldspace, TEXT("Oblivion.esm:00607A"), ActorGrid) : FString();
    const FParityNPC* Stored = Snapshot.NPCs.FindByPredicate([](const FParityNPC& N) { return N.RefKey == AloysRef; });
    const FString MarkerCell = bGridsValid ? GeoCellKey(TamrielWorldspace, TEXT("Oblivion.esm:00607A"), MarkerGrid) : FString();
    const bool bCellChanged = !Stored || Stored->Cell != ActorCell || LastAloysActorCell != ActorCell ||
                              LastAloysMarkerCell != MarkerCell || LastAloysPlayerCell != Snapshot.PlayerCell;
    bool bQuestStagesChanged = Snapshot.QuestStages.Num() != LastAloysQuestStages.Num();
    if (!bQuestStagesChanged)
        for (const TPair<FString, int32>& Stage : Snapshot.QuestStages)
        {
            const int32* PreviousStage = LastAloysQuestStages.Find(Stage.Key);
            if (!PreviousStage || *PreviousStage != Stage.Value) { bQuestStagesChanged = true; break; }
        }
    const TArray<bool> CurrentScheduleActivity = FAloysPackageModel::ScheduleActivity(AloysPackageSource,
        Snapshot.GameMinuteOfDay, Snapshot.GameWeekday);
    bool bScheduleActivityChanged = CurrentScheduleActivity.Num() != LastAloysScheduleActivity.Num();
    if (!bScheduleActivityChanged)
        for (int32 I = 0; I < CurrentScheduleActivity.Num(); ++I)
            if (CurrentScheduleActivity[I] != LastAloysScheduleActivity[I]) { bScheduleActivityChanged = true; break; }
    const bool bInputsChanged = bScheduleActivityChanged || bQuestStagesChanged || bCellChanged || bDistanceCrossed;
    const TCHAR* Trigger = bDistanceCrossed ? TEXT("distance_threshold_crossing") :
                           bQuestStagesChanged ? TEXT("persisted_quest_state_change") :
                           bCellChanged ? TEXT("actor_marker_or_player_cell_change") : TEXT("package_schedule_boundary");
    if (bInputsChanged && EvaluateAloysSchedule(Trigger))
        CaptureAloysActor();
}

void AParityWorld::RunAloysScheduleScenario(const FString& Phase, const FString& ReportFile)
{
    TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
    Report->SetNumberField(TEXT("schema"), 1);
    Report->SetStringField(TEXT("phase"), Phase);
    Report->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString());
    Report->SetStringField(TEXT("scope"), TEXT("Isolated Shipping candidate: source-driven ordered package predicate evaluator and opaque placed-reference placement. It does not render a retail NPC or implement AI movement/actions."));
    Report->SetStringField(TEXT("source_plugin_identity"), TEXT("Oblivion.esm:031867 winning base source AltarESPMain.esp; placed Oblivion.esm:031868; package-link order comes from AloysPackages.json link_ordinal."));
    Report->SetStringField(TEXT("normal_runtime_limits"), TEXT("The ordinary world tick reads the persisted UParityState quest/time snapshot and live player, placed actor and marker transforms. TimeScale=30 is supported by the typed stock global readback. Candidate time advances with actual unpaused world delta while a player is active, including travel when Aloys is unloaded; the title/load-title flow is held at its loaded state. The current project's in-world menus do not pause UWorld, so this code does not freeze those pages by name. Retail title/menu clock semantics are unmeasured. Candidate schedule selection runs on source schedule activation boundary changes, quest-stage changes, actor/marker/player cell changes, or GetDistance threshold crossings; it does not reroll a random fallback at every game minute. Stock scheduler cadence and persistence/reevaluation lifecycle remain experimental. Per-evaluation FRandomStream uses a candidate-only seed. Root-only actors prove package selection state, not visible sleep/wake animation, locomotion or full-world presentation. Live selected-ref cases reported GetInSameCell(marker)=1 in camp and 0 when the exact actor moved to Anvil Lighthouse Basement; GetDistance(player) was 145.94 and 47.62 respectively. Native caller/0x14 identity is not fully mapped."));
    TSharedPtr<FJsonObject> NaturalStock = MakeShared<FJsonObject>();
    NaturalStock->SetNumberField(TEXT("before_game_hour"), 21.983333);
    NaturalStock->SetNumberField(TEXT("before_sleep_033F03"), 0);
    TArray<TSharedPtr<FJsonValue>> NaturalDraws;
    NaturalDraws.Add(MakeShared<FJsonValueNumber>(29));
    NaturalDraws.Add(MakeShared<FJsonValueNumber>(39));
    NaturalStock->SetArrayField(TEXT("initial_evp_random_draws"), NaturalDraws);
    NaturalStock->SetStringField(TEXT("console_release_start_utc"), TEXT("2026-11-29T05:57:09.876Z"));
    NaturalStock->SetStringField(TEXT("console_release_end_utc"), TEXT("2026-11-29T05:57:10.363Z"));
    NaturalStock->SetStringField(TEXT("reopened_utc"), TEXT("2026-11-29T05:57:32.153Z"));
    NaturalStock->SetNumberField(TEXT("after_game_hour"), 22.17);
    NaturalStock->SetNumberField(TEXT("after_sleep_033F03"), 1);
    NaturalStock->SetStringField(TEXT("repeated_true_utc"), TEXT("2026-11-29T05:57:55.835Z"));
    NaturalStock->SetNumberField(TEXT("max_wall_seconds_from_release_to_true_readback"), 45.959);
    NaturalStock->SetNumberField(TEXT("approx_unpaused_seconds"), 22.3);
    NaturalStock->SetBoolField(TEXT("exact_reevaluation_time_sampled"), false);
    NaturalStock->SetStringField(TEXT("before_frame"), TEXT("20261129005709_1.jpg sha256 BF28534C6B3D4514BB3AAA040A26BA68F0CA6C53A53A3261D281AE25BC89C5A1"));
    NaturalStock->SetStringField(TEXT("after_frame"), TEXT("20261129005806_1.jpg sha256 2FE1CBF5862349364A87AED4D03CA47970CFAC2EEA3C668A6E1D8F87703054E5"));
    NaturalStock->SetStringField(TEXT("separation_note"), TEXT("This was a natural unpaused interval after explicit paused-console time/stage setup. No EVP was entered after release. The test establishes an upper-bound observation, not an exact scheduler delay."));
    Report->SetObjectField(TEXT("stock_natural_reevaluation_observation"), NaturalStock);
    TSharedPtr<FJsonObject> Fin2MorningContinuation = MakeShared<FJsonObject>();
    Fin2MorningContinuation->SetNumberField(TEXT("fin_stage"), 2);
    Fin2MorningContinuation->SetNumberField(TEXT("weekday"), 6);
    Fin2MorningContinuation->SetStringField(TEXT("package_form"), TEXT("Oblivion.esm:0BF1D1"));
    Fin2MorningContinuation->SetStringField(TEXT("package_name"), TEXT("Eat"));
    Fin2MorningContinuation->SetBoolField(TEXT("current_package_query_positive_at_05_59"), true);
    Fin2MorningContinuation->SetBoolField(TEXT("current_package_query_positive_at_06_00"), true);
    Fin2MorningContinuation->SetBoolField(TEXT("fresh_evaluator_output_emitted"), false);
    Fin2MorningContinuation->SetBoolField(TEXT("selection_event_observed"), false);
    Fin2MorningContinuation->SetStringField(TEXT("classification"), TEXT("Observed active-package continuity across two explicit readbacks; no fresh evaluator output was emitted, so whether a new selection occurred is unresolved. Do not count this as a natural selection match."));
    Fin2MorningContinuation->SetStringField(TEXT("05_59_frame"), TEXT("20261129011037_1.jpg sha256 d7795b1be828ddee97d5103d6ab775a9ee3ae455dda646412c4c1c6bd239ce2c"));
    Fin2MorningContinuation->SetStringField(TEXT("06_00_frame"), TEXT("20261129011105_1.jpg sha256 29feef7982f68bacd3e7bdb2457a6b5247bc6a2536728c6645b85f1c39f7b988"));
    Report->SetObjectField(TEXT("stock_fin2_morning_active_package_continuation"), Fin2MorningContinuation);
    bCollectAloysEvaluationSamples = true;
    APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
    AParityPlayer* Player = PC ? Cast<AParityPlayer>(PC->GetPawn()) : nullptr;
    UParityState* State = Player ? Player->State() : nullptr;
    bool bPassed = Player && State;
    if (!bPassed)
    {
        Report->SetStringField(TEXT("error"), TEXT("player_or_state_unavailable"));
        Report->SetBoolField(TEXT("passed"), false);
        SaveAndExit(Report, ReportFile);
        return;
    }

    if (Phase == TEXT("aloys-title-clock"))
    {
        const bool bFreshTitle = Player->Page == EParityPage::Title && Player->LoadedSlot == 0;
        const FParitySnapshot FreshTitleStart = State->GetSnapshot();
        const bool bSlot2Exists = State->SlotExists(2);
        const bool bOpenedLoadList = bFreshTitle && bSlot2Exists && Player->SelectTitleOption(3) && Player->Confirm() &&
            Player->Page == EParityPage::TitleLoad;
        const bool bSelectedSavedSlot = bOpenedLoadList && Player->SelectSlot(2) && Player->Confirm() &&
            Player->Page == EParityPage::TitleLoadConfirm && Player->TitleLoadConfirmChoice == 0;
        Report->SetBoolField(TEXT("fresh_process_started_on_title"), bFreshTitle);
        Report->SetBoolField(TEXT("prior_process_slot2_available"), bSlot2Exists);
        Report->SetBoolField(TEXT("title_load_preselection_opened_without_loading"), bSelectedSavedSlot && Player->LoadedSlot == 0);
        Report->SetNumberField(TEXT("fresh_title_minute_before_wait"), FreshTitleStart.GameMinuteOfDay);
        Report->SetNumberField(TEXT("fresh_title_weekday_before_wait"), FreshTitleStart.GameWeekday);
        Report->SetNumberField(TEXT("selected_title_slot"), Player->SelectedSlot);
        if (!bSelectedSavedSlot)
        {
            Report->SetBoolField(TEXT("passed"), false);
            Report->SetStringField(TEXT("error"), TEXT("fresh_title_slot2_preselection_unavailable"));
            SaveAndExit(Report, ReportFile);
            return;
        }

        const float FreshTitleWaitStart = GetWorld()->GetTimeSeconds();
        FTimerHandle FreshTitleHandle;
        GetWorld()->GetTimerManager().SetTimer(FreshTitleHandle,
            FTimerDelegate::CreateWeakLambda(this, [this, Report, ReportFile, FreshTitleStart, FreshTitleWaitStart]
        {
            UParityState* RuntimeState = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
            APlayerController* RuntimePC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
            AParityPlayer* RuntimePlayer = RuntimePC ? Cast<AParityPlayer>(RuntimePC->GetPawn()) : nullptr;
            if (!RuntimeState || !RuntimePlayer)
            {
                Report->SetBoolField(TEXT("passed"), false);
                Report->SetStringField(TEXT("error"), TEXT("fresh_title_wait_state_unavailable"));
                SaveAndExit(Report, ReportFile);
                return;
            }
            const FParitySnapshot BeforeLoad = RuntimeState->GetSnapshot();
            const float FreshTitleElapsed = GetWorld()->GetTimeSeconds() - FreshTitleWaitStart;
            const bool bFreshTitleFrozen = FreshTitleElapsed >= 1.0f && RuntimePlayer->Page == EParityPage::TitleLoadConfirm &&
                RuntimePlayer->LoadedSlot == 0 && BeforeLoad.GameMinuteOfDay == FreshTitleStart.GameMinuteOfDay &&
                BeforeLoad.GameWeekday == FreshTitleStart.GameWeekday &&
                FMath::IsNearlyEqual(BeforeLoad.GameClockRemainderSeconds, FreshTitleStart.GameClockRemainderSeconds, 0.001f);
            Report->SetNumberField(TEXT("fresh_title_preselection_elapsed_world_seconds"), FreshTitleElapsed);
            Report->SetNumberField(TEXT("fresh_title_minute_after_wait"), BeforeLoad.GameMinuteOfDay);
            Report->SetBoolField(TEXT("fresh_title_clock_unchanged_before_yes_load"), bFreshTitleFrozen);
            const bool bLoadedSelectedSlot = bFreshTitleFrozen && RuntimePlayer->Confirm() &&
                RuntimePlayer->Page == EParityPage::Play && RuntimePlayer->LoadedSlot == 2;
            const FParitySnapshot Loaded = RuntimeState->GetSnapshot();
            Report->SetBoolField(TEXT("fresh_process_yes_load_restored_saved_slot"), bLoadedSelectedSlot &&
                Loaded.PlayerCell == TEXT("TamrielLandscape") && Loaded.QuestStages.FindRef(MainQuest) == 3 &&
                Loaded.GameWeekday == 6 && Loaded.GameMinuteOfDay >= 22 * 60);
            Report->SetNumberField(TEXT("loaded_slot_minute_of_day"), Loaded.GameMinuteOfDay);
            Report->SetStringField(TEXT("loaded_slot_player_cell"), Loaded.PlayerCell);
            Report->SetNumberField(TEXT("loaded_slot_main_quest_stage"), Loaded.QuestStages.FindRef(MainQuest));
            const FString LoadedActivePackage = ActiveAloysPackage(Loaded);
            Report->SetStringField(TEXT("loaded_slot_active_package"), LoadedActivePackage);
            Report->SetNumberField(TEXT("loaded_slot_schedule_evaluation_count"), Loaded.ScheduleReevaluationCount);
            if (!Report->GetBoolField(TEXT("fresh_process_yes_load_restored_saved_slot")))
            {
                Report->SetBoolField(TEXT("passed"), false);
                Report->SetStringField(TEXT("error"), TEXT("fresh_process_title_load_did_not_restore_slot2"));
                SaveAndExit(Report, ReportFile);
                return;
            }

            const FParitySnapshot LoadedSlotSnapshot = Loaded;
            const float ActiveWorldStart = GetWorld()->GetTimeSeconds();
            FTimerHandle ActiveWorldHandle;
            GetWorld()->GetTimerManager().SetTimer(ActiveWorldHandle,
                FTimerDelegate::CreateWeakLambda(this, [this, Report, ReportFile, LoadedSlotSnapshot, ActiveWorldStart]
            {
                UParityState* ActiveState = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
                APlayerController* ActivePC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
                AParityPlayer* ActivePlayer = ActivePC ? Cast<AParityPlayer>(ActivePC->GetPawn()) : nullptr;
                if (!ActiveState || !ActivePlayer || ActivePlayer->Page != EParityPage::Play)
                {
                    Report->SetBoolField(TEXT("passed"), false);
                    Report->SetStringField(TEXT("error"), TEXT("active_world_resume_state_unavailable"));
                    SaveAndExit(Report, ReportFile);
                    return;
                }
                const FParitySnapshot AfterActiveWait = ActiveState->GetSnapshot();
                const float ActiveWorldElapsed = GetWorld()->GetTimeSeconds() - ActiveWorldStart;
                const bool bGameplayClockAdvanced = ActiveWorldElapsed >= 2.0f &&
                    (AfterActiveWait.GameWeekday != LoadedSlotSnapshot.GameWeekday ||
                     AfterActiveWait.GameMinuteOfDay > LoadedSlotSnapshot.GameMinuteOfDay);
                Report->SetNumberField(TEXT("active_play_elapsed_world_seconds"), ActiveWorldElapsed);
                Report->SetNumberField(TEXT("active_play_minute_after_wait"), AfterActiveWait.GameMinuteOfDay);
                Report->SetBoolField(TEXT("loaded_gameplay_clock_advanced_with_world_delta"), bGameplayClockAdvanced);
                const FString ActivePackageAfterWait = ActiveAloysPackage(AfterActiveWait);
                const bool bSavedPackageContinuedWithoutNewSelection = !ActiveAloysPackage(LoadedSlotSnapshot).IsEmpty() &&
                    ActivePackageAfterWait == ActiveAloysPackage(LoadedSlotSnapshot) &&
                    AfterActiveWait.ScheduleReevaluationCount == LoadedSlotSnapshot.ScheduleReevaluationCount;
                Report->SetStringField(TEXT("active_package_after_first_gameplay_wait"), ActivePackageAfterWait);
                Report->SetNumberField(TEXT("active_package_schedule_evaluation_count_after_wait"), AfterActiveWait.ScheduleReevaluationCount);
                Report->SetBoolField(TEXT("loaded_active_package_preserved_without_reselection"), bSavedPackageContinuedWithoutNewSelection);

                ActivePlayer->OpenPage(EParityPage::Title);
                const FParitySnapshot LiveTitleStart = ActiveState->GetSnapshot();
                const float LiveTitleWaitStart = GetWorld()->GetTimeSeconds();
                FTimerHandle LiveTitleHandle;
                GetWorld()->GetTimerManager().SetTimer(LiveTitleHandle,
                    FTimerDelegate::CreateWeakLambda(this, [this, Report, ReportFile, LoadedSlotSnapshot, LiveTitleStart, LiveTitleWaitStart]
                {
                    UParityState* TitleState = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
                    APlayerController* TitlePC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
                    AParityPlayer* TitlePlayer = TitlePC ? Cast<AParityPlayer>(TitlePC->GetPawn()) : nullptr;
                    if (!TitleState || !TitlePlayer)
                    {
                        Report->SetBoolField(TEXT("passed"), false);
                        Report->SetStringField(TEXT("error"), TEXT("live_title_wait_state_unavailable"));
                        SaveAndExit(Report, ReportFile);
                        return;
                    }
                    const FParitySnapshot BeforeContinue = TitleState->GetSnapshot();
                    const float LiveTitleElapsed = GetWorld()->GetTimeSeconds() - LiveTitleWaitStart;
                    const bool bLiveTitleFrozen = LiveTitleElapsed >= 1.0f && TitlePlayer->Page == EParityPage::Title &&
                        BeforeContinue.GameMinuteOfDay == LiveTitleStart.GameMinuteOfDay &&
                        BeforeContinue.GameWeekday == LiveTitleStart.GameWeekday &&
                        FMath::IsNearlyEqual(BeforeContinue.GameClockRemainderSeconds, LiveTitleStart.GameClockRemainderSeconds, 0.001f);
                    Report->SetNumberField(TEXT("live_title_wait_elapsed_world_seconds"), LiveTitleElapsed);
                    Report->SetBoolField(TEXT("live_title_continue_clock_unchanged_before_confirm"), bLiveTitleFrozen);
                    const bool bContinuedSavedSlot = bLiveTitleFrozen && TitlePlayer->Confirm() &&
                        TitlePlayer->Page == EParityPage::Play && TitlePlayer->LoadedSlot == 2;
                    const FParitySnapshot Continued = TitleState->GetSnapshot();
                    const bool bSavedClockRestored = bContinuedSavedSlot &&
                        Continued.GameWeekday == LoadedSlotSnapshot.GameWeekday &&
                        Continued.GameMinuteOfDay == LoadedSlotSnapshot.GameMinuteOfDay &&
                        Continued.QuestStages.FindRef(MainQuest) == LoadedSlotSnapshot.QuestStages.FindRef(MainQuest) &&
                        Continued.PlayerCell == LoadedSlotSnapshot.PlayerCell;
                    Report->SetBoolField(TEXT("live_title_continue_restored_latest_saved_slot"), bSavedClockRestored);
                    Report->SetNumberField(TEXT("continued_saved_minute_of_day"), Continued.GameMinuteOfDay);
                    Report->SetBoolField(TEXT("stock_title_clock_semantics_measured"), false);
                    Report->SetBoolField(TEXT("candidate_title_freeze_is_stock_verified"), false);
                    const bool bPassedTitleClock = Report->GetBoolField(TEXT("fresh_title_clock_unchanged_before_yes_load")) &&
                        Report->GetBoolField(TEXT("fresh_process_yes_load_restored_saved_slot")) &&
                        Report->GetBoolField(TEXT("loaded_gameplay_clock_advanced_with_world_delta")) &&
                        Report->GetBoolField(TEXT("loaded_active_package_preserved_without_reselection")) &&
                        bLiveTitleFrozen && bSavedClockRestored;
                    Report->SetBoolField(TEXT("passed"), bPassedTitleClock);
                    SaveAndExit(Report, ReportFile);
                }), 1.2f, false);
            }), 2.4f, false);
        }), 1.2f, false);
        return;
    }

    if (Phase == TEXT("aloys-distance-crossings"))
    {
        State->NewGame();
        const bool bHomeReady = Player->Travel(TEXT("0002C1C1"));
        State->SetQuestStage(MainQuest, 0); // FIN=0
        State->SetQuestStage(SideQuest, 100); // MS46=100
        State->SetGameClock(6, 14 * 60);
        const bool bSeedSaved = bHomeReady && State->SaveSlot(1);
        const bool bSeedLoaded = bSeedSaved && State->LoadSlotIf(1, [](const FParitySnapshot& Snapshot)
        {
            return Snapshot.PlayerCell == TEXT("0002C1C1") && Snapshot.QuestStages.FindRef(MainQuest) == 0 &&
                   Snapshot.QuestStages.FindRef(SideQuest) == 100 && Snapshot.GameWeekday == 6 &&
                   Snapshot.GameMinuteOfDay == 14 * 60;
        });
        const bool bTravelled = bSeedLoaded && Player->Travel(TEXT("TamrielLandscape"));
        bCollectAloysEvaluationSamples = true;
        const bool bCorrectLiveReferences = bTravelled && AloysActor && AloysMarker;
        FString SourceWaitForm, SourceFarForm;
        TSharedPtr<FJsonObject> SourceWaitPackage, SourceFarPackage;
        const bool bFoundSourceWait = AloysPackageSource.IsValid() && FindPackage(AloysPackageSource,
            [](const TSharedPtr<FJsonObject>& Package)
            {
                const TSharedPtr<FJsonObject> Schedule = Package->GetObjectField(TEXT("schedule"));
                return int32(Schedule->GetNumberField(TEXT("start_hour"))) == -1 &&
                    PackageHasCondition(Package, TEXT("GetStage"), MainQuest, TEXT("=="), 0.0) &&
                    PackageHasCondition(Package, TEXT("GetStage"), SideQuest, TEXT(">="), 50.0) &&
                    PackageHasCondition(Package, TEXT("GetInSameCell"), MarkerRef, TEXT("=="), 1.0) &&
                    PackageHasCondition(Package, TEXT("GetDistance"), TEXT("Oblivion.esm:000014"), TEXT("<"), 10000.0);
            }, SourceWaitForm, SourceWaitPackage);
        const bool bFoundSourceFar = AloysPackageSource.IsValid() && FindPackage(AloysPackageSource,
            [](const TSharedPtr<FJsonObject>& Package)
            {
                const TSharedPtr<FJsonObject> Schedule = Package->GetObjectField(TEXT("schedule"));
                return int32(Schedule->GetNumberField(TEXT("start_hour"))) == -1 &&
                    PackageHasCondition(Package, TEXT("GetStage"), SideQuest, TEXT("=="), 100.0);
            }, SourceFarForm, SourceFarPackage);
        double InitialDistance = 0.0;
        const bool bPlacedBelow = bCorrectLiveReferences && PlacePlayerAtAloysDistance(Player, AloysActor, State, 9999.0, InitialDistance);
        const bool bInitialEvaluation = bPlacedBelow && EvaluateAloysSchedule(TEXT("distance_fixture_initial_below"));
        const int32 InitialEvaluationCount = State->GetSnapshot().ScheduleReevaluationCount;
        const FString InitialPackage = ActiveAloysPackage(State->GetSnapshot());
        const float DistanceProbeStartWorldSeconds = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.f;
        const FVector ActorLocation = AloysActor ? AloysActor->GetActorLocation() : FVector::ZeroVector;
        Report->SetBoolField(TEXT("fixture_loaded_and_travelled_normally"), bSeedLoaded && bTravelled);
        Report->SetBoolField(TEXT("source_actor_and_marker_are_live_instances"), bCorrectLiveReferences);
        Report->SetStringField(TEXT("actual_actor_ref"), AloysRef);
        Report->SetStringField(TEXT("actual_marker_ref"), MarkerRef);
        Report->SetNumberField(TEXT("FIN_main_stage"), State->GetSnapshot().QuestStages.FindRef(MainQuest));
        Report->SetNumberField(TEXT("MS46_side_stage"), State->GetSnapshot().QuestStages.FindRef(SideQuest));
        Report->SetNumberField(TEXT("weekday"), State->GetSnapshot().GameWeekday);
        Report->SetNumberField(TEXT("minute_of_day_at_start"), State->GetSnapshot().GameMinuteOfDay);
        Report->SetStringField(TEXT("parameter_identity_limit"), TEXT("Runtime distance is measured between the named live Aloys actor instance and player actor transform; stock GetDistance caller/0x14 referent remains incompletely mapped."));
        Report->SetStringField(TEXT("placement_method"), TEXT("The normal travel API spawned the sourced actor and marker; diagnostic player teleports then placed the live capsule center at measured radii. CharacterMovement was set to MOVE_None only to hold those controlled probes steady."));
        Report->SetNumberField(TEXT("initial_target_distance_tes"), 9999.0);
        Report->SetNumberField(TEXT("initial_actual_distance_tes"), InitialDistance);
        Report->SetNumberField(TEXT("initial_schedule_evaluation_count"), InitialEvaluationCount);
        Report->SetBoolField(TEXT("source_case10_wait_and_far_rows_found"), bFoundSourceWait && bFoundSourceFar);
        Report->SetStringField(TEXT("source_wait_form_from_predicates"), SourceWaitForm);
        Report->SetStringField(TEXT("source_far_form_from_predicates"), SourceFarForm);
        Report->SetStringField(TEXT("initial_candidate_package"), InitialPackage);
        SetVectorArrayField(Report, TEXT("live_actor_xyz_cm"), ActorLocation);
        SetVectorArrayField(Report, TEXT("initial_player_xyz_cm"), Player->GetActorLocation());
        if (!bInitialEvaluation)
        {
            Report->SetBoolField(TEXT("passed"), false);
            Report->SetStringField(TEXT("error"), TEXT("distance_fixture_seed_or_initial_evaluation_failed"));
            SaveAndExit(Report, ReportFile);
            return;
        }

        FTimerHandle ExactPlacementHandle;
        GetWorld()->GetTimerManager().SetTimer(ExactPlacementHandle,
            FTimerDelegate::CreateWeakLambda(this, [this, Report, ReportFile, InitialEvaluationCount, InitialDistance, DistanceProbeStartWorldSeconds,
                bFoundSourceWait, bFoundSourceFar, SourceWaitForm, SourceFarForm, InitialPackage]
        {
            UParityState* ExactState = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
            APlayerController* ExactPC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
            AParityPlayer* ExactPlayer = ExactPC ? Cast<AParityPlayer>(ExactPC->GetPawn()) : nullptr;
            double ExactDistance = 0.0;
            const bool bExactPlaced = ExactState && ExactPlayer && PlacePlayerAtAloysDistance(ExactPlayer, AloysActor, ExactState, 10000.0, ExactDistance);
            FTimerHandle ExactWaitHandle;
            GetWorld()->GetTimerManager().SetTimer(ExactWaitHandle,
                FTimerDelegate::CreateWeakLambda(this, [this, Report, ReportFile, InitialEvaluationCount, InitialDistance, DistanceProbeStartWorldSeconds,
                    bFoundSourceWait, bFoundSourceFar, SourceWaitForm, SourceFarForm, InitialPackage, bExactPlaced, ExactDistance]
            {
                UParityState* ExactStateAfter = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
                APlayerController* ExactPCAfter = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
                AParityPlayer* ExactPlayerAfter = ExactPCAfter ? Cast<AParityPlayer>(ExactPCAfter->GetPawn()) : nullptr;
                if (!ExactStateAfter || !ExactPlayerAfter || !bExactPlaced)
                {
                    Report->SetBoolField(TEXT("passed"), false);
                    Report->SetStringField(TEXT("error"), TEXT("distance_exact_boundary_placement_failed"));
                    SaveAndExit(Report, ReportFile);
                    return;
                }
                const int32 ExactCount = ExactStateAfter->GetSnapshot().ScheduleReevaluationCount;
                const FString ExactPackage = ActiveAloysPackage(ExactStateAfter->GetSnapshot());
                const FVector ExactPlayerXYZ = ExactPlayerAfter->GetActorLocation();
                Report->SetNumberField(TEXT("exact_10000_actual_distance_tes"), ExactDistance);
                Report->SetNumberField(TEXT("exact_10000_evaluation_count"), ExactCount);
                Report->SetBoolField(TEXT("exact_10000_crossing_reevaluated_once"), ExactCount == InitialEvaluationCount + 1);
                Report->SetStringField(TEXT("exact_10000_candidate_package"), ExactPackage);
                SetVectorArrayField(Report, TEXT("exact_10000_player_xyz_cm"), ExactPlayerXYZ);

                double AboveDistance = 0.0;
                const bool bAbovePlaced = PlacePlayerAtAloysDistance(ExactPlayerAfter, AloysActor, ExactStateAfter, 10001.0, AboveDistance);
                FTimerHandle AboveWaitHandle;
                GetWorld()->GetTimerManager().SetTimer(AboveWaitHandle,
                    FTimerDelegate::CreateWeakLambda(this, [this, Report, ReportFile, InitialEvaluationCount, InitialDistance,
                        DistanceProbeStartWorldSeconds, bFoundSourceWait, bFoundSourceFar, SourceWaitForm, SourceFarForm, InitialPackage,
                        ExactCount, ExactDistance, ExactPackage, bAbovePlaced, AboveDistance]
                {
                    UParityState* AboveState = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
                    APlayerController* AbovePC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
                    AParityPlayer* AbovePlayer = AbovePC ? Cast<AParityPlayer>(AbovePC->GetPawn()) : nullptr;
                    if (!AboveState || !AbovePlayer || !bAbovePlaced)
                    {
                        Report->SetBoolField(TEXT("passed"), false);
                        Report->SetStringField(TEXT("error"), TEXT("distance_above_boundary_placement_failed"));
                        SaveAndExit(Report, ReportFile);
                        return;
                    }
                    const int32 AboveCount = AboveState->GetSnapshot().ScheduleReevaluationCount;
                    const FString AbovePackage = ActiveAloysPackage(AboveState->GetSnapshot());
                    const FVector AbovePlayerXYZ = AbovePlayer->GetActorLocation();
                    Report->SetNumberField(TEXT("above_10001_actual_distance_tes"), AboveDistance);
                    Report->SetNumberField(TEXT("above_10001_evaluation_count"), AboveCount);
                    Report->SetBoolField(TEXT("10000_to_10001_same_side_did_not_reevaluate"), AboveCount == ExactCount);
                    Report->SetStringField(TEXT("above_10001_candidate_package"), AbovePackage);
                    SetVectorArrayField(Report, TEXT("above_10001_player_xyz_cm"), AbovePlayerXYZ);

                    double ReturnBelowDistance = 0.0;
                    const bool bReturnBelowPlaced = PlacePlayerAtAloysDistance(AbovePlayer, AloysActor, AboveState, 9999.0, ReturnBelowDistance);
                    FTimerHandle ReturnBelowWaitHandle;
                    GetWorld()->GetTimerManager().SetTimer(ReturnBelowWaitHandle,
                        FTimerDelegate::CreateWeakLambda(this, [this, Report, ReportFile, InitialEvaluationCount, InitialDistance,
                            DistanceProbeStartWorldSeconds, bFoundSourceWait, bFoundSourceFar, SourceWaitForm, SourceFarForm, InitialPackage,
                            ExactCount, ExactPackage, ExactDistance, AboveCount, AbovePackage, AboveDistance,
                            bReturnBelowPlaced, ReturnBelowDistance]
                    {
                        UParityState* FinalState = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
                        APlayerController* FinalPC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
                        AParityPlayer* FinalPlayer = FinalPC ? Cast<AParityPlayer>(FinalPC->GetPawn()) : nullptr;
                        if (!FinalState || !FinalPlayer || !bReturnBelowPlaced)
                        {
                            Report->SetBoolField(TEXT("passed"), false);
                            Report->SetStringField(TEXT("error"), TEXT("distance_return_below_placement_failed"));
                            SaveAndExit(Report, ReportFile);
                            return;
                        }
                        const FParitySnapshot BeforeSave = FinalState->GetSnapshot();
                        const int32 FinalCount = BeforeSave.ScheduleReevaluationCount;
                        const FString ReturnBelowPackage = ActiveAloysPackage(BeforeSave);
                        const FVector FinalPlayerXYZ = FinalPlayer->GetActorLocation();
                        FIntPoint ActorGrid(0, 0), MarkerGrid(0, 0);
                        const bool bSameCampCell = Terrain && Terrain->WorldPositionToGrid(AloysActor->GetActorLocation(), ActorGrid) &&
                            Terrain->WorldPositionToGrid(AloysMarker->GetActorLocation(), MarkerGrid) && ActorGrid == MarkerGrid;
                        Report->SetNumberField(TEXT("return_below_9999_actual_distance_tes"), ReturnBelowDistance);
                        Report->SetNumberField(TEXT("return_below_9999_evaluation_count"), FinalCount);
                        Report->SetBoolField(TEXT("above_to_below_crossing_reevaluated_once"), FinalCount == AboveCount + 1);
                        Report->SetStringField(TEXT("return_below_9999_candidate_package"), ReturnBelowPackage);
                        Report->SetBoolField(TEXT("same_camp_grid_for_actor_and_marker"), bSameCampCell);
                        Report->SetStringField(TEXT("actor_geo_grid"), FString::Printf(TEXT("[%d,%d]"), ActorGrid.X, ActorGrid.Y));
                        Report->SetStringField(TEXT("marker_geo_grid"), FString::Printf(TEXT("[%d,%d]"), MarkerGrid.X, MarkerGrid.Y));
                        Report->SetNumberField(TEXT("runtime_FIN_main_stage"), BeforeSave.QuestStages.FindRef(MainQuest));
                        Report->SetNumberField(TEXT("runtime_MS46_side_stage"), BeforeSave.QuestStages.FindRef(SideQuest));
                        Report->SetNumberField(TEXT("runtime_player_minute_after_probes"), BeforeSave.GameMinuteOfDay);
                        SetVectorArrayField(Report, TEXT("return_below_9999_player_xyz_cm"), FinalPlayerXYZ);
                        Report->SetBoolField(TEXT("case10_same_saved_source_state"), BeforeSave.QuestStages.FindRef(MainQuest) == 0 &&
                            BeforeSave.QuestStages.FindRef(SideQuest) == 100 && BeforeSave.PlayerCell == TEXT("TamrielLandscape") && bSameCampCell);
                        const float ProbeElapsedWorldSeconds = GetWorld()->GetTimeSeconds() - DistanceProbeStartWorldSeconds;
                        const bool bPackageTransitionsMatchSource = bFoundSourceWait && bFoundSourceFar &&
                            InitialPackage == SourceWaitForm && ActiveAloysPackage(FinalState->GetSnapshot()) == SourceWaitForm &&
                            ExactPackage == SourceFarForm && AbovePackage == ExactPackage && ReturnBelowPackage == SourceWaitForm;
                        Report->SetNumberField(TEXT("probe_sequence_elapsed_world_seconds"), ProbeElapsedWorldSeconds);
                        Report->SetBoolField(TEXT("candidate_package_transitions_match_source_rows"), bPackageTransitionsMatchSource);
                        Report->SetBoolField(TEXT("distance_strict_threshold_runtime_sequence_passed"),
                            FMath::Abs(InitialDistance - 9999.0) < 0.005 && FMath::Abs(ExactDistance - 10000.0) < 0.005 &&
                            FMath::Abs(AboveDistance - 10001.0) < 0.005 && FMath::Abs(ReturnBelowDistance - 9999.0) < 0.005 &&
                            ExactCount == InitialEvaluationCount + 1 && AboveCount == ExactCount && FinalCount == AboveCount + 1 &&
                            BeforeSave.GameMinuteOfDay == 14 * 60 && ProbeElapsedWorldSeconds < 2.0f && bPackageTransitionsMatchSource);
                        const bool bSaved = FinalState->SaveSlot(2);
                        const bool bReloaded = bSaved && FinalState->LoadSlotIf(2, [](const FParitySnapshot&) { return true; });
                        const FParitySnapshot& Reloaded = FinalState->GetSnapshot();
                        Report->SetBoolField(TEXT("threshold_state_persisted_and_reloaded"), bReloaded &&
                            Reloaded.QuestStages.FindRef(MainQuest) == BeforeSave.QuestStages.FindRef(MainQuest) &&
                            Reloaded.QuestStages.FindRef(SideQuest) == BeforeSave.QuestStages.FindRef(SideQuest) &&
                            Reloaded.GameMinuteOfDay == BeforeSave.GameMinuteOfDay && Reloaded.PlayerCell == BeforeSave.PlayerCell &&
                            Reloaded.NPCs.ContainsByPredicate([&](const FParityNPC& NPC)
                            { return NPC.RefKey == AloysRef && NPC.ActivePackageKey == SourceWaitForm; }));
                        Report->SetStringField(TEXT("stock_control"), TEXT("Live retail: same named actor, FIN=0/MS46=100, same-cell camp, distances 9999=>wait true; 10000 and 10001=>false. Candidate here measures the named actor/player transforms and exercises its normal Tick threshold transitions; native GetDistance caller referent is still unresolved."));
                        TArray<TSharedPtr<FJsonValue>> TickSamples;
                        for (const FAloysEvaluationSample& Sample : AloysEvaluationSamples)
                        {
                            TSharedPtr<FJsonObject> SampleJson = MakeShared<FJsonObject>();
                            SampleJson->SetStringField(TEXT("trigger"), Sample.Trigger);
                            SampleJson->SetNumberField(TEXT("minute_of_day"), Sample.MinuteOfDay);
                            SampleJson->SetNumberField(TEXT("distance_argument_tes"), Sample.DistanceArgumentTES);
                            SampleJson->SetNumberField(TEXT("world_elapsed_seconds"), Sample.WorldSeconds - DistanceProbeStartWorldSeconds);
                            SampleJson->SetStringField(TEXT("selected_package_form"), Sample.PackageForm);
                            TickSamples.Add(MakeShared<FJsonValueObject>(SampleJson));
                        }
                        Report->SetArrayField(TEXT("normal_tick_evaluation_samples"), TickSamples);
                        const bool bFinalPass = Report->GetBoolField(TEXT("case10_same_saved_source_state")) &&
                            Report->GetBoolField(TEXT("distance_strict_threshold_runtime_sequence_passed")) &&
                            Report->GetBoolField(TEXT("candidate_package_transitions_match_source_rows")) &&
                            Report->GetBoolField(TEXT("threshold_state_persisted_and_reloaded"));
                        Report->SetBoolField(TEXT("passed"), bFinalPass);
                        SaveAndExit(Report, ReportFile);
            }), 0.4f, false);
        }), 0.4f, false);
            }), 0.4f, false);
        }), 0.4f, false);
        return;
    }

    if (Phase == TEXT("aloys-clock-offcell"))
    {
        State->NewGame();
        const bool bHomeReady = Player->Travel(TEXT("0002C1C1"));
        State->SetQuestStage(MainQuest, 3);
        State->SetQuestStage(SideQuest, 0);
        State->SetGameClock(6, 21 * 60 + 59);
        const bool bSavedSeed = bHomeReady && State->SaveSlot(1);
        const bool bLoadedSeed = bSavedSeed && State->LoadSlotIf(1, [](const FParitySnapshot& S)
        {
            return S.PlayerCell == TEXT("0002C1C1") && S.GameWeekday == 6 && S.GameMinuteOfDay == 21 * 60 + 59;
        });
        const float StartWorldSeconds = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.f;
        Report->SetBoolField(TEXT("saved_and_loaded_before_offcell_wait"), bLoadedSeed);
        Report->SetStringField(TEXT("player_cell_during_wait"), State->GetSnapshot().PlayerCell);
        Report->SetBoolField(TEXT("Aloys_unloaded_during_wait"), !bAloysRuntimeEnabled && !AloysActor && !AloysMarker);
        Report->SetNumberField(TEXT("seed_weekday"), 6);
        Report->SetNumberField(TEXT("seed_minute_of_day"), 21 * 60 + 59);
        Report->SetNumberField(TEXT("stock_time_scale_game_seconds_per_real_second"), 30.0);
        if (!bHomeReady || !bLoadedSeed)
        {
            Report->SetBoolField(TEXT("passed"), false);
            Report->SetStringField(TEXT("error"), TEXT("offcell_seed_save_or_load_failed"));
            SaveAndExit(Report, ReportFile);
            return;
        }
        FTimerHandle ClockHandle;
        GetWorld()->GetTimerManager().SetTimer(ClockHandle, FTimerDelegate::CreateWeakLambda(this, [this, Report, ReportFile, StartWorldSeconds]
        {
            UParityState* RuntimeState = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
            if (!RuntimeState)
            {
                Report->SetBoolField(TEXT("passed"), false);
                Report->SetStringField(TEXT("error"), TEXT("offcell_clock_state_unavailable"));
                SaveAndExit(Report, ReportFile);
                return;
            }
            const FParitySnapshot BeforeSave = RuntimeState->GetSnapshot();
            Report->SetNumberField(TEXT("elapsed_world_seconds"), GetWorld()->GetTimeSeconds() - StartWorldSeconds);
            Report->SetNumberField(TEXT("minute_after_offcell_wait"), BeforeSave.GameMinuteOfDay);
            Report->SetNumberField(TEXT("weekday_after_offcell_wait"), BeforeSave.GameWeekday);
            Report->SetNumberField(TEXT("schedule_reevaluations_without_Aloys_loaded"), BeforeSave.ScheduleReevaluationCount);
            Report->SetBoolField(TEXT("clock_advanced_without_Aloys_loaded"), BeforeSave.GameMinuteOfDay >= 22 * 60 && !bAloysRuntimeEnabled);
            const bool bSaved = RuntimeState->SaveSlot(2);
            const bool bReloaded = bSaved && RuntimeState->LoadSlotIf(2, [](const FParitySnapshot&) { return true; });
            const FParitySnapshot& AfterLoad = RuntimeState->GetSnapshot();
            Report->SetBoolField(TEXT("offcell_updated_clock_persisted_and_reloaded"), bReloaded &&
                AfterLoad.GameMinuteOfDay == BeforeSave.GameMinuteOfDay && AfterLoad.GameWeekday == BeforeSave.GameWeekday &&
                AfterLoad.QuestStages.FindRef(MainQuest) == BeforeSave.QuestStages.FindRef(MainQuest));
            const bool bPassedClock = bReloaded && BeforeSave.GameMinuteOfDay >= 22 * 60 && !bAloysRuntimeEnabled &&
                BeforeSave.ScheduleReevaluationCount == 0 && Report->GetBoolField(TEXT("offcell_updated_clock_persisted_and_reloaded"));
            Report->SetBoolField(TEXT("passed"), bPassedClock);
            SaveAndExit(Report, ReportFile);
        }), 2.2f, false);
        return;
    }

    const bool bNormalEveningRoute = Phase == TEXT("aloys-normal-route");
    const bool bNormalMorningRoute = Phase == TEXT("aloys-morning-route");
    const bool bNormalMorningDrawReplay = Phase == TEXT("aloys-morning-draw-replay");
    if (bNormalEveningRoute || bNormalMorningRoute || bNormalMorningDrawReplay)
    {
        State->NewGame();
        const bool bHomeReady = Player->Travel(TEXT("0002C1C1"));
        State->SetQuestStage(MainQuest, 3);
        State->SetQuestStage(SideQuest, 0);
        const int32 StartMinute = (bNormalMorningRoute || bNormalMorningDrawReplay) ? 5 * 60 + 59 : 21 * 60 + 59;
        State->SetGameClock(6, StartMinute);
        const FParitySnapshot SeedSnapshot = State->GetSnapshot();
        const bool bSeedSaved = bHomeReady && State->SaveSlot(1);
        const bool bSeedLoaded = bSeedSaved && State->LoadSlotIf(1, [StartMinute](const FParitySnapshot& S)
        {
            return S.PlayerCell == TEXT("0002C1C1") && S.QuestStages.FindRef(MainQuest) == 3 &&
                   S.QuestStages.FindRef(SideQuest) == 0 && S.GameWeekday == 6 && S.GameMinuteOfDay == StartMinute;
        });
        const FParitySnapshot LoadedSnapshot = State->GetSnapshot();
        Report->SetBoolField(TEXT("fixture_state_saved_then_reloaded"), bSeedLoaded);
        Report->SetBoolField(TEXT("quest_and_clock_values_came_from_loaded_snapshot"),
            bSeedLoaded && LoadedSnapshot.QuestStages.FindRef(MainQuest) == SeedSnapshot.QuestStages.FindRef(MainQuest) &&
            LoadedSnapshot.GameMinuteOfDay == SeedSnapshot.GameMinuteOfDay);
        Report->SetBoolField(TEXT("fixture_inputs_are_diagnostic_seed"), true);
        Report->SetNumberField(TEXT("seed_main_quest_stage"), LoadedSnapshot.QuestStages.FindRef(MainQuest));
        Report->SetNumberField(TEXT("seed_side_quest_stage"), LoadedSnapshot.QuestStages.FindRef(SideQuest));
        Report->SetNumberField(TEXT("seed_weekday"), LoadedSnapshot.GameWeekday);
        Report->SetNumberField(TEXT("seed_minute_of_day"), LoadedSnapshot.GameMinuteOfDay);
        Report->SetStringField(TEXT("clock_seed_evidence"), TEXT("Candidate state in slot 1 before ordinary Tamriel travel; six-day/21:59 or 05:59 is a diagnostic fixture input."));
        const bool bTravelled = bSeedLoaded && Player->Travel(TEXT("TamrielLandscape"));
        const double DesiredTESDistance = 145.94;
        const double DesiredWorldDistance = DesiredTESDistance * TESUnitsToCentimeters;
        constexpr double PlayerCapsuleHalfHeightCm = 90.0;
        const double HorizontalOffsetCm = FMath::Sqrt(FMath::Max(0.0, FMath::Square(DesiredWorldDistance) - FMath::Square(PlayerCapsuleHalfHeightCm)));
        const FVector ActorOrigin = AloysActor ? AloysActor->GetActorLocation() : FVector::ZeroVector;
        const FVector DesiredPlayerOrigin = ActorOrigin + FVector(HorizontalOffsetCm, 0.0, PlayerCapsuleHalfHeightCm);
        if (bTravelled && AloysActor && AloysMarker)
        {
            Player->RestorePose(FTransform(Player->GetActorRotation(), DesiredPlayerOrigin));
            State->SetPlayer(TEXT("TamrielLandscape"), FTransform(Player->GetActorRotation(), Player->GetActorLocation()));
        }
        Report->SetBoolField(TEXT("ordinary_player_travel_api_entered_tamriel"), bTravelled);
        Report->SetBoolField(TEXT("source_placed_actor_and_marker_spawned"), bTravelled && AloysActor && AloysMarker);
        Report->SetStringField(TEXT("source_package_or_spawn_error"), AloysPackageDataError);
        Report->SetBoolField(TEXT("source_visual_asset_loaded"), false);
        Report->SetStringField(TEXT("appearance_claim"), TEXT("none; source identities use root-only AActor instances with no mesh or animation"));
        Report->SetStringField(TEXT("storage_parent_provenance"), TEXT("Oblivion.esm:023777; not used as the geographic cell"));
        Report->SetStringField(TEXT("actor_ref"), AloysRef);
        Report->SetStringField(TEXT("actor_base"), AloysBase);
        Report->SetStringField(TEXT("same_cell_marker_ref"), MarkerRef);
        Report->SetStringField(TEXT("geographic_cell"), TEXT("Oblivion.esm:00607A"));
        Report->SetNumberField(TEXT("geographic_grid_x"), 26);
        Report->SetNumberField(TEXT("geographic_grid_y"), 2);
        Report->SetNumberField(TEXT("desired_actor_to_player_distance_tes"), DesiredTESDistance);
        Report->SetNumberField(TEXT("player_capsule_half_height_cm"), PlayerCapsuleHalfHeightCm);
        Report->SetNumberField(TEXT("player_horizontal_offset_cm_from_live_actor_origin"), HorizontalOffsetCm);
        Report->SetStringField(TEXT("player_pose_setup"), TEXT("Diagnostic teleport from the live source actor origin: X plus computed horizontal offset, Z plus capsule half-height. Absolute source actor origin and post-tick player transform are both reported; this matches distance, not an exact stock pose."));
        bPassed = bPassed && bHomeReady && bSeedSaved && bSeedLoaded && bTravelled && AloysActor && AloysMarker;
        Report->SetBoolField(TEXT("ordinary_home_route_ready"), bHomeReady);
        if (bNormalMorningDrawReplay)
        {
            TArray<int32> RecordedDraws;
            FString StockSelectedForm;
            const bool bStockCaseLoaded = FindStockFallbackCase(3, TEXT("06:00"), RecordedDraws, StockSelectedForm);
            const bool bPreBoundaryEvaluation = bStockCaseLoaded && EvaluateAloysSchedule(TEXT("pre_boundary_seed_evaluation"));
            if (bStockCaseLoaded && bPreBoundaryEvaluation)
            {
                PendingAloysRecordedDraws = RecordedDraws;
                bUseRecordedAloysDrawsAtNextEvaluation = true;
            }
            Report->SetBoolField(TEXT("stock_fallback_case_loaded_from_fixture"), bStockCaseLoaded);
            Report->SetStringField(TEXT("stock_selected_form_from_fixture"), StockSelectedForm);
            Report->SetBoolField(TEXT("normal_preboundary_evaluation_succeeded"), bPreBoundaryEvaluation);
            Report->SetBoolField(TEXT("recorded_stock_draws_queued_for_next_ordinary_tick"),
                bStockCaseLoaded && bPreBoundaryEvaluation && bUseRecordedAloysDrawsAtNextEvaluation);
            bPassed = bPassed && bStockCaseLoaded && bPreBoundaryEvaluation;
        }
        if (!bPassed)
        {
            Report->SetBoolField(TEXT("passed"), false);
            SaveAndExit(Report, ReportFile);
            return;
        }

        FTimerHandle CaptureHandle;
        GetWorld()->GetTimerManager().SetTimer(CaptureHandle, FTimerDelegate::CreateWeakLambda(this,
            [this, Report, ReportFile, bNormalEveningRoute, bNormalMorningRoute, bNormalMorningDrawReplay]
        {
            UParityState* RuntimeState = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
            APlayerController* RuntimePC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
            AParityPlayer* RuntimePlayer = RuntimePC ? Cast<AParityPlayer>(RuntimePC->GetPawn()) : nullptr;
            if (!RuntimeState || !RuntimePlayer || !AloysActor || !AloysMarker)
            {
                Report->SetStringField(TEXT("error"), TEXT("normal_route_capture_state_unavailable"));
                Report->SetBoolField(TEXT("passed"), false);
                SaveAndExit(Report, ReportFile);
                return;
            }
            const FParitySnapshot& Runtime = RuntimeState->GetSnapshot();
            const FParityNPC* NPC = Runtime.NPCs.FindByPredicate([](const FParityNPC& N) { return N.RefKey == AloysRef; });
            const FVector ActorLocation = AloysActor->GetActorLocation();
            const FVector MarkerLocation = AloysMarker->GetActorLocation();
            const FVector PlayerLocation = RuntimePlayer->GetActorLocation();
            const double DistanceTES = FVector::Dist(ActorLocation, PlayerLocation) / TESUnitsToCentimeters;
            FIntPoint ActorGrid, MarkerGrid;
            FIntPoint PlayerGrid;
            const bool bActorGrid = Terrain && Terrain->WorldPositionToGrid(ActorLocation, ActorGrid);
            const bool bMarkerGrid = Terrain && Terrain->WorldPositionToGrid(MarkerLocation, MarkerGrid);
            const bool bPlayerGrid = Terrain && Terrain->WorldPositionToGrid(PlayerLocation, PlayerGrid);
            Report->SetBoolField(TEXT("ordinary_world_tick_evaluated_loaded_snapshot"), NPC && !NPC->ActivePackageKey.IsEmpty());
            Report->SetStringField(TEXT("runtime_player_cell"), Runtime.PlayerCell);
            Report->SetNumberField(TEXT("runtime_main_quest_stage"), Runtime.QuestStages.FindRef(MainQuest));
            Report->SetNumberField(TEXT("runtime_side_quest_stage"), Runtime.QuestStages.FindRef(SideQuest));
            Report->SetNumberField(TEXT("runtime_weekday"), Runtime.GameWeekday);
            Report->SetNumberField(TEXT("runtime_minute_of_day"), Runtime.GameMinuteOfDay);
            Report->SetNumberField(TEXT("runtime_game_clock_remainder_seconds"), Runtime.GameClockRemainderSeconds);
            Report->SetNumberField(TEXT("schedule_reevaluation_count"), Runtime.ScheduleReevaluationCount);
            Report->SetNumberField(TEXT("stock_time_scale_game_seconds_per_real_second"), 30.0);
            Report->SetBoolField(TEXT("stock_time_scale_source_backed"), true);
            Report->SetBoolField(TEXT("stock_scheduler_cadence_verified"), false);
            Report->SetStringField(TEXT("candidate_rng"), TEXT("FMath::Rand seed -> local FRandomStream; not stock RNG"));
            const FString PackageBeforeSave = NPC ? NPC->ActivePackageKey : FString();
            Report->SetStringField(TEXT("candidate_current_package"), NPC ? NPC->ActivePackageKey : FString());
            TArray<TSharedPtr<FJsonValue>> EvaluationRows;
            for (const FAloysEvaluationSample& Sample : AloysEvaluationSamples)
            {
                TSharedPtr<FJsonObject> Evaluation = MakeShared<FJsonObject>();
                Evaluation->SetStringField(TEXT("trigger"), Sample.Trigger);
                Evaluation->SetNumberField(TEXT("weekday"), Sample.Weekday);
                Evaluation->SetNumberField(TEXT("minute_of_day"), Sample.MinuteOfDay);
                Evaluation->SetNumberField(TEXT("world_elapsed_seconds"), Sample.WorldSeconds);
                Evaluation->SetStringField(TEXT("selected_source_package"), Sample.PackageForm);
                Evaluation->SetBoolField(TEXT("used_recorded_stock_random_draws"), Sample.bUsedRecordedRandomDraws);
                Evaluation->SetNumberField(TEXT("random_draws_consumed"), Sample.RandomDrawsConsumed);
                Evaluation->SetNumberField(TEXT("distance_argument_tes"), Sample.DistanceArgumentTES);
                if (Sample.bUsedRecordedRandomDraws)
                {
                    TArray<TSharedPtr<FJsonValue>> RecordedValues;
                    for (const int32 Draw : Sample.RecordedRandomDraws)
                        RecordedValues.Add(MakeShared<FJsonValueNumber>(Draw));
                    Evaluation->SetArrayField(TEXT("recorded_random_draw_input"), RecordedValues);
                }
                EvaluationRows.Add(MakeShared<FJsonValueObject>(Evaluation));
            }
            Report->SetArrayField(TEXT("ordinary_tick_evaluations"), EvaluationRows);
            if (bNormalMorningRoute || bNormalMorningDrawReplay)
            {
                TArray<int32> StockDraws;
                FString StockForm;
                const bool bStockCase = FindStockFallbackCase(3, TEXT("06:00"), StockDraws, StockForm);
                TArray<TSharedPtr<FJsonValue>> DrawValues;
                for (const int32 Draw : StockDraws) DrawValues.Add(MakeShared<FJsonValueNumber>(Draw));
                TSharedPtr<FJsonObject> StockComparison = MakeShared<FJsonObject>();
                StockComparison->SetStringField(TEXT("row_type"), bNormalMorningRoute
                    ? TEXT("uncontrolled_candidate_rng_comparison")
                    : TEXT("recorded_stock_draw_injected_at_model_generator_boundary"));
                StockComparison->SetBoolField(TEXT("stock_fixture_case_found"), bStockCase);
                StockComparison->SetArrayField(TEXT("stock_evaluator_draws"), DrawValues);
                StockComparison->SetStringField(TEXT("stock_selected_form"), StockForm);
                StockComparison->SetStringField(TEXT("candidate_selected_form"), PackageBeforeSave);
                StockComparison->SetBoolField(TEXT("package_form_matches_stock"), bStockCase && PackageBeforeSave == StockForm);
                StockComparison->SetBoolField(TEXT("stock_random_generator_reproduced"), false);
                StockComparison->SetStringField(TEXT("limit"), bNormalMorningRoute
                    ? TEXT("Uncontrolled candidate FRandomStream is not the retail RNG; a differing package form is an unmatched comparison row.")
                    : TEXT("Recorded stock draw was supplied to FAloysPackageModel input on the ordinary world-tick reevaluation; the selector and live placed actor/player state still ran."));
                if (bNormalMorningDrawReplay)
                {
                    bool bReplayTickObserved = false;
                    for (const FAloysEvaluationSample& Sample : AloysEvaluationSamples)
                        bReplayTickObserved |= Sample.Trigger == TEXT("package_schedule_boundary") &&
                            Sample.MinuteOfDay == 6 * 60 && Sample.bUsedRecordedRandomDraws &&
                            Sample.RandomDrawsConsumed == StockDraws.Num() && Sample.PackageForm == StockForm;
                    StockComparison->SetBoolField(TEXT("ordinary_tick_consumed_recorded_draw_and_selected_stock_form"), bReplayTickObserved);
                    Report->SetBoolField(TEXT("paired_stock_draw_ordinary_tick_matched"), bReplayTickObserved);
                }
                Report->SetObjectField(bNormalMorningRoute ? TEXT("uncontrolled_stock_draw_comparison")
                    : TEXT("stock_draw_ordinary_tick_replay"), StockComparison);
            }
            TArray<TSharedPtr<FJsonValue>> PlayerXYZ;
            PlayerXYZ.Add(MakeShared<FJsonValueNumber>(PlayerLocation.X));
            PlayerXYZ.Add(MakeShared<FJsonValueNumber>(PlayerLocation.Y));
            PlayerXYZ.Add(MakeShared<FJsonValueNumber>(PlayerLocation.Z));
            Report->SetArrayField(TEXT("player_xyz_cm"), PlayerXYZ);
            TArray<TSharedPtr<FJsonValue>> ActorXYZ;
            ActorXYZ.Add(MakeShared<FJsonValueNumber>(ActorLocation.X));
            ActorXYZ.Add(MakeShared<FJsonValueNumber>(ActorLocation.Y));
            ActorXYZ.Add(MakeShared<FJsonValueNumber>(ActorLocation.Z));
            Report->SetArrayField(TEXT("actor_xyz_cm"), ActorXYZ);
            TArray<TSharedPtr<FJsonValue>> MarkerXYZ;
            MarkerXYZ.Add(MakeShared<FJsonValueNumber>(MarkerLocation.X));
            MarkerXYZ.Add(MakeShared<FJsonValueNumber>(MarkerLocation.Y));
            MarkerXYZ.Add(MakeShared<FJsonValueNumber>(MarkerLocation.Z));
            Report->SetArrayField(TEXT("marker_xyz_cm"), MarkerXYZ);
            Report->SetNumberField(TEXT("actor_to_player_distance_tes"), DistanceTES);
            Report->SetBoolField(TEXT("player_within_5_tes_of_measured_stock_distance"), FMath::Abs(DistanceTES - 145.94) < 5.0);
            Report->SetBoolField(TEXT("actor_and_marker_same_candidate_grid"), bActorGrid && bMarkerGrid && ActorGrid == MarkerGrid);
            Report->SetBoolField(TEXT("player_near_actor_candidate_grid"), bActorGrid && bPlayerGrid && ActorGrid == PlayerGrid);
            Report->SetStringField(TEXT("presentation_limit"), TEXT("No rendered NPC, body mesh, animation, sleep pose or locomotion is implemented; this capture verifies data-driven package state on the ordinary travel/tick path."));

            TSharedPtr<FJsonObject> Root;
            FString SourceError;
            bool bSourceLoaded = FAloysPackageModel::Load(FPaths::ProjectContentDir() / TEXT("ParityData/AloysPackages.json"), Root, SourceError);
            FString ExpectedSleepForm;
            TSharedPtr<FJsonObject> ExpectedSleepPackage;
            const bool bFoundSleep = bSourceLoaded && FindPackage(Root, [](const TSharedPtr<FJsonObject>& Package)
            {
                const TSharedPtr<FJsonObject> Schedule = Package->GetObjectField(TEXT("schedule"));
                return Schedule->GetStringField(TEXT("kind_name")) == TEXT("Sleep") &&
                       int32(Schedule->GetNumberField(TEXT("start_hour"))) == 22 &&
                       int32(Schedule->GetNumberField(TEXT("duration_hours"))) == 8 &&
                       PackageHasCondition(Package, TEXT("GetStage"), MainQuest, TEXT(">"), 2.0);
            }, ExpectedSleepForm, ExpectedSleepPackage);
            Report->SetStringField(TEXT("source_derived_expected_sleep_form"), ExpectedSleepForm);
            const bool bExpectedSleepNow = bNormalEveningRoute
                ? Runtime.GameMinuteOfDay >= 22 * 60
                : (Runtime.GameMinuteOfDay >= 22 * 60 || Runtime.GameMinuteOfDay < 6 * 60);
            Report->SetBoolField(TEXT("candidate_sleep_selection_matches_source_time"),
                bFoundSleep && bExpectedSleepNow == (NPC && NPC->ActivePackageKey == ExpectedSleepForm));

            const FParitySnapshot BeforeSave = Runtime;
            const bool bSavedRuntime = RuntimeState->SaveSlot(2);
            const bool bReloadedRuntime = bSavedRuntime && RuntimeState->LoadSlotIf(2, [](const FParitySnapshot&) { return true; });
            const FParitySnapshot& Reloaded = RuntimeState->GetSnapshot();
            Report->SetBoolField(TEXT("normal_tick_state_saved_and_reloaded"), bReloadedRuntime);
            Report->SetBoolField(TEXT("reloaded_package_and_quest_clock_match"), bReloadedRuntime &&
                Reloaded.NPCs.ContainsByPredicate([&](const FParityNPC& N) { return N.RefKey == AloysRef && N.ActivePackageKey == PackageBeforeSave; }) &&
                Reloaded.QuestStages.FindRef(MainQuest) == BeforeSave.QuestStages.FindRef(MainQuest) &&
                Reloaded.GameMinuteOfDay == BeforeSave.GameMinuteOfDay && Reloaded.PlayerCell == BeforeSave.PlayerCell);
            const bool bDesiredPackageSelected = bNormalEveningRoute
                ? PackageBeforeSave == ExpectedSleepForm
                : PackageBeforeSave != ExpectedSleepForm;
            const bool bClockBoundaryCrossed = bNormalEveningRoute
                ? BeforeSave.GameMinuteOfDay >= 22 * 60
                : BeforeSave.GameMinuteOfDay >= 6 * 60;
            const bool bDrawReplayPassed = !bNormalMorningDrawReplay || Report->GetBoolField(TEXT("paired_stock_draw_ordinary_tick_matched"));
            const bool bPassedRoute = bFoundSleep && !PackageBeforeSave.IsEmpty() && bDesiredPackageSelected && bDrawReplayPassed &&
                bClockBoundaryCrossed && BeforeSave.ScheduleReevaluationCount >= 2 &&
                Report->GetBoolField(TEXT("player_within_5_tes_of_measured_stock_distance")) && bReloadedRuntime &&
                Report->GetBoolField(TEXT("reloaded_package_and_quest_clock_match"));
            Report->SetBoolField(TEXT("passed"), bPassedRoute);
            SaveAndExit(Report, ReportFile);
        }), 2.6f, false);
        return;
    }

    State->NewGame();
    State->SetQuestStage(MainQuest, 3);
    State->SetGameClock(0, 21 * 60 + 59);
    const bool bTravelled = Player->Travel(TEXT("TamrielLandscape"));
    Report->SetBoolField(TEXT("normal_travel_api_entered_tamriel"), bTravelled);
    Report->SetBoolField(TEXT("source_actor_and_marker_spawned"), bTravelled && AloysActor && AloysMarker);
    Report->SetStringField(TEXT("actor_ref"), AloysRef);
    Report->SetStringField(TEXT("actor_base"), AloysBase);
    Report->SetStringField(TEXT("storage_parent_provenance"), TEXT("Oblivion.esm:023777; retained as storage metadata, not used as geographic cell"));
    Report->SetStringField(TEXT("geographic_cell"), TEXT("Oblivion.esm:00607A"));
    Report->SetNumberField(TEXT("geographic_grid_x"), 26);
    Report->SetNumberField(TEXT("geographic_grid_y"), 2);
    Report->SetBoolField(TEXT("source_visual_asset_loaded"), false);
    Report->SetStringField(TEXT("appearance_claim"), TEXT("none; spawned AActor has a root only and no visible mesh"));
    bPassed &= bTravelled && AloysActor && AloysMarker;
    if (bPassed)
    {
        const TArray<FParityNPC>& Npcs = State->GetSnapshot().NPCs;
        const FParityNPC* Record = Npcs.FindByPredicate([](const FParityNPC& N) { return N.RefKey == AloysRef; });
        Report->SetBoolField(TEXT("state_record_written"), Record && Record->BaseKey == AloysBase);
        Report->SetStringField(TEXT("storage_parent_not_geography_test"), Record ? Record->Cell : FString());
        bPassed &= Record && Record->BaseKey == AloysBase;
        EvaluateAloysSchedule(TEXT("normal_initial_tick"));
        const FParityNPC* AfterTick = State->GetSnapshot().NPCs.FindByPredicate([](const FParityNPC& N) { return N.RefKey == AloysRef; });
        Report->SetBoolField(TEXT("normal_tick_selected_source_package"), AfterTick && !AfterTick->ActivePackageKey.IsEmpty());
        Report->SetStringField(TEXT("candidate_current_package"), AfterTick ? AfterTick->ActivePackageKey : FString());
        Report->SetBoolField(TEXT("candidate_random_generator_is_retail"), false);
    }

    TSharedPtr<FJsonObject> SourceRoot;
    FString SourceError;
    const FString SourcePath = FPaths::ProjectContentDir() / TEXT("ParityData/AloysPackages.json");
    const bool bSourceValid = FAloysPackageModel::Load(SourcePath, SourceRoot, SourceError);
    Report->SetBoolField(TEXT("source_data_validated"), bSourceValid);
    Report->SetStringField(TEXT("source_validation_error"), SourceError);
    bPassed &= bSourceValid;

    if (bSourceValid)
    {
        TArray<TSharedPtr<FJsonValue>> SleepBoundaryRows;
        FString SleepForm;
        TSharedPtr<FJsonObject> SleepPackage;
        const bool bFoundSleep = FindPackage(SourceRoot, [](const TSharedPtr<FJsonObject>& Package)
        {
            const TSharedPtr<FJsonObject> Schedule = Package->GetObjectField(TEXT("schedule"));
            return Schedule->GetStringField(TEXT("kind_name")) == TEXT("Sleep") &&
                   int32(Schedule->GetNumberField(TEXT("start_hour"))) == 22 &&
                   int32(Schedule->GetNumberField(TEXT("duration_hours"))) == 8 &&
                   PackageHasCondition(Package, TEXT("GetStage"), MainQuest, TEXT(">"), 2.0);
        }, SleepForm, SleepPackage);
        const TPair<int32, int32> TimeCases[] = {
            {21 * 60 + 59, 2159}, {22 * 60, 2200}, {5 * 60 + 59, 559}, {6 * 60, 600}
        };
        for (int32 Stage : {2, 3})
            for (const TPair<int32, int32>& Time : TimeCases)
            {
                FAloysModelInput Input;
                Input.MinuteOfDay = Time.Key;
                Input.Weekday = 0;
                Input.QuestStages.Add(MainQuest, Stage);
                Input.IncludedForms.Add(SleepForm);
                const FAloysModelResult Result = FAloysPackageModel::Evaluate(SourceRoot, Input);
                const bool bExpectedFromSource = Stage > 2 && (Time.Key >= 22 * 60 || Time.Key < 6 * 60);
                const bool bActual = Result.Decisions.Num() == 1 && Result.Decisions[0].bEligible;
                TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
                Row->SetNumberField(TEXT("FIN2_or_3_stage"), Stage);
                Row->SetNumberField(TEXT("minute_of_day"), Time.Key);
                Row->SetNumberField(TEXT("label_hhmm"), Time.Value);
                Row->SetBoolField(TEXT("model_sleep_predicate_eligible"), bActual);
                Row->SetBoolField(TEXT("matches_source_schedule_and_condition"), bActual == bExpectedFromSource);
                Row->SetBoolField(TEXT("source_predicate_control_only"), true);
                FString StockEvidenceClass = TEXT("No stock runtime selection or active-package evidence for this row; source predicate result only.");
                if (Stage == 2 && (Time.Key == 21 * 60 + 59 || Time.Key == 22 * 60))
                    StockEvidenceClass = TEXT("Stock evaluator selected fallback Eat 0BF1D1 with emitted draws; this does not mean the Sleep package was selected.");
                else if (Stage == 2 && (Time.Key == 5 * 60 + 59 || Time.Key == 6 * 60))
                    StockEvidenceClass = TEXT("Active Eat 0BF1D1 query remained positive at both times, but fresh evaluator output was absent; selection event unresolved, not a natural-match claim.");
                else if (Stage == 3 && Time.Key == 21 * 60 + 59)
                    StockEvidenceClass = TEXT("Stock evaluator selected fallback Explore 01DC54 with emitted draws; Sleep source predicate is false.");
                else if (Stage == 3 && Time.Key == 22 * 60)
                    StockEvidenceClass = TEXT("Stock evaluator readback selected Sleep 033F03 after EVP; direct selected-package observation.");
                else if (Stage == 3 && Time.Key == 5 * 60 + 59)
                    StockEvidenceClass = TEXT("Sleep 033F03 was active on explicit current-package readback; no distinct selection event is established by this row.");
                else if (Stage == 3 && Time.Key == 6 * 60)
                    StockEvidenceClass = TEXT("Stock evaluator selected fallback Find 0BF1D0 on emitted draw 5; Sleep source predicate is false.");
                Row->SetStringField(TEXT("stock_runtime_evidence_classification"), StockEvidenceClass);
                Row->SetBoolField(TEXT("natural_sleep_selection_match_claimed"), false);
                Row->SetStringField(TEXT("package_form_from_source_data"), SleepForm);
                SleepBoundaryRows.Add(MakeShared<FJsonValueObject>(Row));
                bPassed &= Result.bValid && bActual == bExpectedFromSource;
            }
        Report->SetArrayField(TEXT("sleep_22_to_06_boundary_controls"), SleepBoundaryRows);
        Report->SetBoolField(TEXT("sleep_source_row_found"), bFoundSleep);
        bPassed &= bFoundSleep;

        FString CountdownForm;
        TSharedPtr<FJsonObject> CountdownPackage;
        const bool bFoundCountdown = FindPackage(SourceRoot, [](const TSharedPtr<FJsonObject>& Package)
        {
            const TSharedPtr<FJsonObject> Schedule = Package->GetObjectField(TEXT("schedule"));
            return Schedule->GetStringField(TEXT("kind_name")) == TEXT("Wander") &&
                   int32(Schedule->GetNumberField(TEXT("start_hour"))) == 6 &&
                   int32(Schedule->GetNumberField(TEXT("weekday"))) == 1 &&
                   PackageHasCondition(Package, TEXT("GetStage"), MainQuest, TEXT(">"), 1.0);
        }, CountdownForm, CountdownPackage);
        TArray<TSharedPtr<FJsonValue>> CountdownRows;
        if (bFoundCountdown)
        {
            for (int32 Stage : {1, 2, 3, 4, 5})
            {
                FAloysModelInput Input;
                Input.MinuteOfDay = 6 * 60;
                Input.Weekday = 1;
                Input.QuestStages.Add(MainQuest, Stage);
                Input.IncludedForms.Add(CountdownForm);
                const FAloysModelResult Result = FAloysPackageModel::Evaluate(SourceRoot, Input);
                TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
                Row->SetNumberField(TEXT("synthetic_main_stage"), Stage);
                Row->SetBoolField(TEXT("countdown_predicate_eligible"), Result.Decisions.Num() == 1 && Result.Decisions[0].bEligible);
                Row->SetBoolField(TEXT("stock_main_quest_stage_observed"), Stage == 2 || Stage == 3);
                CountdownRows.Add(MakeShared<FJsonValueObject>(Row));
                const bool bExpected = Stage > 1 && Stage < 5;
                bPassed &= Result.bValid && (Result.Decisions.Num() == 1 && Result.Decisions[0].bEligible) == bExpected;
            }
            FAloysModelInput WeekdaySixInput;
            WeekdaySixInput.MinuteOfDay = 6 * 60;
            WeekdaySixInput.Weekday = 6;
            WeekdaySixInput.QuestStages.Add(MainQuest, 3);
            WeekdaySixInput.IncludedForms.Add(CountdownForm);
            const FAloysModelResult WeekdaySixResult = FAloysPackageModel::Evaluate(SourceRoot, WeekdaySixInput);
            TSharedPtr<FJsonObject> WeekdaySix = MakeShared<FJsonObject>();
            WeekdaySix->SetNumberField(TEXT("weekday"), 6);
            WeekdaySix->SetNumberField(TEXT("minute_of_day"), 360);
            WeekdaySix->SetNumberField(TEXT("FIN_main_stage"), 3);
            WeekdaySix->SetBoolField(TEXT("candidate_countdown_eligible"), WeekdaySixResult.Decisions.Num() == 1 && WeekdaySixResult.Decisions[0].bEligible);
            WeekdaySix->SetBoolField(TEXT("stock_readback_countdown_033F01"), false);
            WeekdaySix->SetStringField(TEXT("stock_evidence"), TEXT("aloys-live-20261129 checkpoint: weekday 6 at 06:00 returned countdown 033F01=0"));
            Report->SetObjectField(TEXT("countdown_weekday6_stock_control"), WeekdaySix);
            bPassed &= WeekdaySixResult.bValid && WeekdaySixResult.Decisions.Num() == 1 && !WeekdaySixResult.Decisions[0].bEligible;
        }
        Report->SetArrayField(TEXT("countdown_stage_controls"), CountdownRows);
        Report->SetStringField(TEXT("countdown_package_form_from_source_data"), CountdownForm);
        Report->SetStringField(TEXT("countdown_stage_limit_note"), TEXT("Main-quest stages 2 and 3 were observed in the stock FIN boundary run; stages 1,4,5 are predicate controls. The separate side-quest MS46 stage list is 10,20,25,30,40,41,45,50,100; stage49 is not an authored stage."));
        Report->SetBoolField(TEXT("countdown_source_row_found"), bFoundCountdown);
        bPassed &= bFoundCountdown;

        TArray<TSharedPtr<FJsonValue>> NativePredicateRows;
        FString WaitForm;
        TSharedPtr<FJsonObject> WaitPackage;
        const bool bFoundWait = FindPackage(SourceRoot, [](const TSharedPtr<FJsonObject>& Package)
        {
            return PackageHasCondition(Package, TEXT("GetStage"), SideQuest, TEXT(">="), 50.0) &&
                   PackageHasCondition(Package, TEXT("GetDistance"), TEXT("Oblivion.esm:000014"), TEXT("<"), 10000.0);
        }, WaitForm, WaitPackage);
        if (bFoundWait)
        {
            struct FControl { int32 MainStage; int32 SideStage; bool bSameCell; double Distance; const TCHAR* Name; };
            const FControl Controls[] = {
                {0, 45, true, 145.94, TEXT("stock_MS46_stage45_false")},
                {0, 100, true, 145.94, TEXT("stock_MS46_side_effect_stage100_true")},
                {0, 100, true, 9999.0, TEXT("stock_distance9999_true")},
                {0, 100, true, 10000.0, TEXT("stock_distance10000_false")},
                {0, 100, true, 10001.0, TEXT("stock_distance10001_false")},
                {1, 100, true, 9999.0, TEXT("stock_main_stage1_false")},
                {0, 100, false, 47.62, TEXT("stock_same_cell_false_different_world_cell")},
                {0, 49, true, 9999.0, TEXT("synthetic_side_stage49")},
                {0, 50, true, 9999.0, TEXT("synthetic_side_stage50")},
                {0, 100, false, 145.94, TEXT("synthetic_same_cell_false")}
            };
            for (const FControl& Control : Controls)
            {
                FAloysModelInput Input;
                Input.MinuteOfDay = 12 * 60;
                Input.Weekday = 0;
                Input.QuestStages.Add(MainQuest, Control.MainStage);
                Input.QuestStages.Add(SideQuest, Control.SideStage);
                Input.ActorCellKey = Control.bSameCell ? TEXT("Oblivion.esm:00003C:00607A:[26,2]") : TEXT("Oblivion.esm:AnvilLighthouseBasement");
                Input.SameCellReferenceCellKey = TEXT("Oblivion.esm:00003C:00607A:[26,2]");
                Input.bSameCell = Control.bSameCell;
                Input.DistanceArgumentTES = Control.Distance;
                Input.IncludedForms.Add(WaitForm);
                const FAloysModelResult Result = FAloysPackageModel::Evaluate(SourceRoot, Input);
                const bool bEligible = Result.Decisions.Num() == 1 && Result.Decisions[0].bEligible;
                const bool bExpected = Control.MainStage == 0 && Control.SideStage >= 50 && Control.bSameCell && Control.Distance < 10000.0;
                TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
                Row->SetStringField(TEXT("case"), Control.Name);
                Row->SetNumberField(TEXT("main_quest_stage"), Control.MainStage);
                Row->SetNumberField(TEXT("side_stage"), Control.SideStage);
                Row->SetBoolField(TEXT("same_cell_input"), Control.bSameCell);
                Row->SetStringField(TEXT("actor_cell_key"), Input.ActorCellKey);
                Row->SetStringField(TEXT("same_cell_marker_cell_key"), Input.SameCellReferenceCellKey);
                Row->SetNumberField(TEXT("distance_argument_tes"), Control.Distance);
                Row->SetBoolField(TEXT("candidate_eligible"), bEligible);
                Row->SetBoolField(TEXT("matches_decoded_ctda"), bEligible == bExpected);
                const bool bStockObserved = FString(Control.Name).StartsWith(TEXT("stock_"));
                Row->SetBoolField(TEXT("stock_observed_control"), bStockObserved);
                if (bStockObserved)
                {
                    Row->SetBoolField(TEXT("stock_expected_active"), bExpected);
                    Row->SetBoolField(TEXT("model_matches_stock"), bEligible == bExpected);
                    bPassed &= bEligible == bExpected;
                }
                if (Control.SideStage == 45)
                {
                    Row->SetStringField(TEXT("stock_frame"), TEXT("20261129012046_1.jpg"));
                    Row->SetStringField(TEXT("stock_frame_sha256"), TEXT("35ed8f56276d8fa404aa4c1f9826e6a4be294d8dfbd14a8b7235ab6151766297"));
                    Row->SetStringField(TEXT("stock_result"), TEXT("FIN0/MS46 stage45; wait 033F00 false"));
                }
                else if (Control.SideStage == 100 && Control.MainStage == 0 && Control.bSameCell && FMath::IsNearlyEqual(Control.Distance, 145.94))
                {
                    Row->SetStringField(TEXT("stock_frame"), TEXT("20261129012132_1.jpg"));
                    Row->SetStringField(TEXT("stock_frame_sha256"), TEXT("c79a6d040215f61eaa6084b4bff1854d880c6c2eb3306577645f26f19707b0a0"));
                    Row->SetStringField(TEXT("stock_result"), TEXT("SetStage MS46 50 caused actual stage100; same cell=1; distance=145.94; wait 033F00 current package=1"));
                }
                else if (Control.SideStage == 100 && Control.MainStage == 0 && Control.bSameCell && Control.Distance == 9999.0)
                {
                    Row->SetStringField(TEXT("stock_frame"), TEXT("20261129012325_1.jpg"));
                    Row->SetStringField(TEXT("stock_frame_sha256"), TEXT("63251b338c7d9a9c78420ab40af841a7e83c6cf474ba44ce440780d2ea971edf"));
                    Row->SetStringField(TEXT("stock_result"), TEXT("FIN0/MS46 stage100; same cell=1; distance=9999; wait=1"));
                }
                else if (Control.SideStage == 100 && Control.MainStage == 0 && Control.bSameCell && Control.Distance == 10000.0)
                {
                    Row->SetStringField(TEXT("stock_frame"), TEXT("20261129012359_1.jpg"));
                    Row->SetStringField(TEXT("stock_frame_sha256"), TEXT("98dbe44b9eeacfe640384698f59c1df31a0e1a3b88f57c785459d4d8cec558b1"));
                    Row->SetStringField(TEXT("stock_result"), TEXT("FIN0/MS46 stage100; same cell=1; distance=10000; wait=0"));
                }
                else if (Control.SideStage == 100 && Control.MainStage == 0 && Control.bSameCell && Control.Distance == 10001.0)
                {
                    Row->SetStringField(TEXT("stock_frame"), TEXT("20261129012427_1.jpg"));
                    Row->SetStringField(TEXT("stock_frame_sha256"), TEXT("cacdf35d82399e7839c43a973fd909a14d1c6511cd008a25ee059243d5397b12"));
                    Row->SetStringField(TEXT("stock_result"), TEXT("FIN0/MS46 stage100; same cell=1; distance=10001; wait=0"));
                }
                else if (Control.SideStage == 100 && Control.MainStage == 0 && !Control.bSameCell && FMath::IsNearlyEqual(Control.Distance, 47.62))
                {
                    Row->SetStringField(TEXT("actor_ref"), AloysRef);
                    Row->SetStringField(TEXT("same_cell_marker_ref"), MarkerRef);
                    Row->SetNumberField(TEXT("actual_quoted_actor_to_player_distance"), 47.62);
                    Row->SetNumberField(TEXT("same_cell_marker_world_cell_grid_x"), 26);
                    Row->SetNumberField(TEXT("same_cell_marker_world_cell_grid_y"), 2);
                    Row->SetStringField(TEXT("stock_frame"), TEXT("20261129013310_1.jpg"));
                    Row->SetStringField(TEXT("stock_frame_sha256"), TEXT("5185fbef70e2b95b467621cf69f6872f8b3ef563379b3e0ccf2aa6a5d111601a"));
                    Row->SetStringField(TEXT("stock_result"), TEXT("In Anvil Lighthouse Basement, exact ref 031868 was moved near player; marker remained at camp grid26,2. Selected Aloys evaluator reported samecell=0, GetDistance player=47.62, wait=0."));
                    Row->SetBoolField(TEXT("spatial_cell_keys_derived_from_stock_observation"),
                        Input.ActorCellKey != Input.SameCellReferenceCellKey);
                }
                else if (Control.MainStage == 1 && Control.SideStage == 100 && Control.bSameCell && Control.Distance == 9999.0)
                {
                    Row->SetStringField(TEXT("stock_frame"), TEXT("20261129012722_1.jpg"));
                    Row->SetStringField(TEXT("stock_frame_sha256"), TEXT("78a0482e4ff23c7970d26240b3f34fe7a7ad28dab2c76b7cd682fc693aa9b581"));
                    Row->SetStringField(TEXT("stock_result"), TEXT("FIN1/MS46 stage100; same cell=1; distance=9999; wait=0"));
                }
                NativePredicateRows.Add(MakeShared<FJsonValueObject>(Row));
                bPassed &= Result.bValid && bEligible == bExpected;
            }
        }
        Report->SetArrayField(TEXT("source_predicate_controls"), NativePredicateRows);
        Report->SetStringField(TEXT("wait_package_form_from_source_data"), WaitForm);
        Report->SetBoolField(TEXT("wait_package_source_row_found"), bFoundWait);
        Report->SetStringField(TEXT("native_predicate_limit"), TEXT("Static decode proves strict GetDistance <10000 and GetInSameCell pointer equality at +0x80. Live evaluator on selected ref 031868 reports same-cell=1 against marker 031544 at camp, and same-cell=0 after ref 031868 moved to Anvil Lighthouse Basement while marker stayed at camp; matched distances are 145.94 and 47.62. Candidate derives its same-cell control from explicit actor and marker cell keys. Native scheduler thisObj and raw 0x14 referent are not fully mapped."));
        bPassed &= bFoundWait;

        FString FixturePath = FPaths::ProjectContentDir() / TEXT("ParityData/AloysFallbackComparison.json");
        FParse::Value(FCommandLine::Get(), TEXT("AloysFallbackFixture="), FixturePath);
        FString FixtureText;
        TSharedPtr<FJsonObject> Fixture;
        const bool bFixtureLoaded = FFileHelper::LoadFileToString(FixtureText, *FixturePath) && ParseJson(FixtureText, Fixture);
        Report->SetBoolField(TEXT("stock_fallback_fixture_loaded"), bFixtureLoaded);
        Report->SetStringField(TEXT("stock_fallback_fixture_path"), FPaths::ConvertRelativePathToFull(FixturePath));
        Report->SetStringField(TEXT("stock_fallback_scope"), bFixtureLoaded ? Fixture->GetStringField(TEXT("scope")) : FString());
        TArray<TSharedPtr<FJsonValue>> FallbackRows;
        if (bFixtureLoaded)
        {
            FAloysModelInput BaseInput;
            BaseInput.bRequireRecordedRandomDraws = true;
            const TArray<TSharedPtr<FJsonValue>>* FixtureConditions = nullptr;
            if (Fixture->TryGetArrayField(TEXT("conditions"), FixtureConditions) && FixtureConditions)
                for (const TSharedPtr<FJsonValue>& Value : *FixtureConditions)
                {
                    const TSharedPtr<FJsonObject> Row = Value.IsValid() ? Value->AsObject() : nullptr;
                    if (Row.IsValid()) BaseInput.IncludedForms.Add(Row->GetStringField(TEXT("form")));
                }
            const TArray<TSharedPtr<FJsonValue>>* SourcePackages = nullptr;
            SourceRoot->TryGetArrayField(TEXT("packages"), SourcePackages);
            int32 MinLink = MAX_int32, MaxLink = MIN_int32;
            if (SourcePackages)
                for (const TSharedPtr<FJsonValue>& Value : *SourcePackages)
                {
                    const TSharedPtr<FJsonObject> Package = Value.IsValid() ? Value->AsObject() : nullptr;
                    if (Package.IsValid() && BaseInput.IncludedForms.Contains(Package->GetStringField(TEXT("form"))))
                    {
                        const int32 Link = int32(Package->GetNumberField(TEXT("link_ordinal")));
                        MinLink = FMath::Min(MinLink, Link); MaxLink = FMath::Max(MaxLink, Link);
                    }
                }
            BaseInput.FirstLinkOrdinal = MinLink;
            BaseInput.LastLinkOrdinal = MaxLink;
            const TArray<TSharedPtr<FJsonValue>>* Cases = nullptr;
            const bool bCases = Fixture->TryGetArrayField(TEXT("cases"), Cases) && Cases;
            if (bCases)
            {
                for (const TSharedPtr<FJsonValue>& CaseValue : *Cases)
                {
                    const TSharedPtr<FJsonObject> Case = CaseValue.IsValid() ? CaseValue->AsObject() : nullptr;
                    if (!Case.IsValid()) continue;
                    FAloysModelInput Input = BaseInput;
                    FString Time;
                    int32 DrawIndex = 0;
                    Case->TryGetStringField(TEXT("time"), Time);
                    if (!ParseClock(Time, Input.MinuteOfDay)) continue;
                    const TArray<TSharedPtr<FJsonValue>>* Draws = nullptr;
                    if (Case->TryGetArrayField(TEXT("evaluator_draws"), Draws) && Draws)
                        for (const TSharedPtr<FJsonValue>& Draw : *Draws) Input.RecordedRandomDraws.Add(int32(Draw->AsNumber()));
                    FString StockSelected;
                    Case->TryGetStringField(TEXT("selected"), StockSelected);
                    const FAloysModelResult Result = FAloysPackageModel::Evaluate(SourceRoot, Input);
                    const bool bMatches = Result.bValid && Result.SelectedForm == StockSelected &&
                                          Result.RandomDrawsConsumed == Input.RecordedRandomDraws.Num();
                    TSharedPtr<FJsonObject> Row = EvaluateToJson(Result);
                    Row->SetStringField(TEXT("case_time"), Time);
                    Row->SetNumberField(TEXT("recorded_fin_stage"), Case->GetNumberField(TEXT("fin_stage")));
                    Row->SetArrayField(TEXT("stock_evaluator_draws"), [&]() { TArray<TSharedPtr<FJsonValue>> A; for (int32 Draw : Input.RecordedRandomDraws) A.Add(MakeShared<FJsonValueNumber>(Draw)); return A; }());
                    Row->SetStringField(TEXT("stock_observed_selected_form"), StockSelected);
                    Row->SetBoolField(TEXT("matches_stock_case"), bMatches);
                    Row->SetBoolField(TEXT("stock_rng_reproduced"), false);
                    const TSharedPtr<FJsonObject>* Frames = nullptr;
                    if (Case->TryGetObjectField(TEXT("retail_frames"), Frames) && Frames && Frames->IsValid()) Row->SetObjectField(TEXT("retail_frame_pins"), *Frames);
                    FallbackRows.Add(MakeShared<FJsonValueObject>(Row));
                    bPassed &= bMatches;
                }
            }
            Report->SetBoolField(TEXT("stock_fallback_cases_present"), bCases && Cases && !Cases->IsEmpty());
            Report->SetNumberField(TEXT("fallback_first_link_ordinal_from_fixture_forms"), MinLink);
            Report->SetNumberField(TEXT("fallback_last_link_ordinal_from_fixture_forms"), MaxLink);
            bPassed &= bCases && Cases && !Cases->IsEmpty() && MinLink <= MaxLink;

            const TArray<TArray<int32>> SyntheticDraws = { {20}, {21, 50}, {21, 51}, {100, 100} };
            TArray<TSharedPtr<FJsonValue>> SyntheticRows;
            for (int32 I = 0; I < SyntheticDraws.Num(); ++I)
            {
                FAloysModelInput Input = BaseInput;
                Input.MinuteOfDay = 12 * 60;
                Input.RecordedRandomDraws = SyntheticDraws[I];
                const FAloysModelResult Result = FAloysPackageModel::Evaluate(SourceRoot, Input);
                TSharedPtr<FJsonObject> Row = EvaluateToJson(Result);
                Row->SetStringField(TEXT("classification"), TEXT("synthetic held-out threshold control; no retail outcome claimed"));
                SyntheticRows.Add(MakeShared<FJsonValueObject>(Row));
                bPassed &= Result.bValid && Result.RandomDrawsConsumed == Input.RecordedRandomDraws.Num();
            }
            Report->SetArrayField(TEXT("synthetic_fallback_threshold_controls"), SyntheticRows);
        }
        Report->SetArrayField(TEXT("stock_fallback_case_results"), FallbackRows);
        bPassed &= bFixtureLoaded;
    }
    Report->SetBoolField(TEXT("passed"), bPassed);
    SaveAndExit(Report, ReportFile);
}
