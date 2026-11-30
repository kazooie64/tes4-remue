#include "ParityPlacedActorScenario.h"
#include "ParityGame.h"
#include "ParityPlacedActor.h"
#include "ParityState.h"
#include "ParityWorld.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "HAL/PlatformMisc.h"
#include "Misc/SecureHash.h"
#include <limits>

namespace
{
using JObject = TSharedRef<FJsonObject>;
JObject Object() { return MakeShared<FJsonObject>(); }
TArray<TSharedPtr<FJsonValue>> VectorJson(const FVector& V)
{
    return {MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)};
}
const FString RefKey(TEXT("Oblivion.esm:00BC82"));
const FString BaseKey(TEXT("Oblivion.esm:00A27B"));
const FString SourceCell(TEXT("Oblivion.esm:0308D3"));
const FString PlayerCell(TEXT("Atlas:Oblivion.esm:0308D3"));
const FString DiagnosticControlRef(TEXT("diagnostic:same-base-control"));

struct FUISelectionResult
{
    bool bOpenedMenu = false;
    bool bSelectedLoad = false;
    bool bSelectedSlot = false;
    bool bOpenedConfirmation = false;
    bool bSelectedYes = false;
    bool bConfirmed = false;
};

FUISelectionResult LoadSlotThroughOrdinaryUI(AParityPlayer& Player, int32 Slot, bool bTitleMenu)
{
    FUISelectionResult Result;
    if (bTitleMenu)
    {
        Player.OpenPage(EParityPage::Title);
        Result.bOpenedMenu = Player.Page == EParityPage::Title;
        Result.bSelectedLoad = Result.bOpenedMenu && Player.SelectTitleOption(3) && Player.Confirm() && Player.Page == EParityPage::TitleLoad;
    }
    else
    {
        Player.OpenPage(EParityPage::Play);
        Player.OpenPage(EParityPage::Load);
        Result.bOpenedMenu = Player.Page == EParityPage::Load;
        Result.bSelectedLoad = Result.bOpenedMenu;
    }
    Result.bSelectedSlot = Result.bSelectedLoad && Player.SelectSlot(Slot);
    const EParityPage ConfirmPage = bTitleMenu ? EParityPage::TitleLoadConfirm : EParityPage::LoadConfirm;
    Result.bOpenedConfirmation = Result.bSelectedSlot && Player.Confirm() && Player.Page == ConfirmPage;
    Result.bSelectedYes = Result.bOpenedConfirmation && Player.SelectLoadConfirmationChoice(1);
    Result.bConfirmed = Result.bSelectedYes && Player.Confirm() && Player.Page == EParityPage::Play && Player.LoadedSlot == Slot;
    return Result;
}

FString SlotFileHash(int32 Slot)
{
    const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("SaveGames"), FString::Printf(TEXT("OblivionParitySlot%d.sav"), Slot));
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.IsEmpty()) return FString();
    uint8 Digest[20];
    FSHA1::HashBuffer(Bytes.GetData(), Bytes.Num(), Digest);
    return BytesToHex(Digest, UE_ARRAY_COUNT(Digest));
}

bool SameActorRecord(const FParityNPC* Actual, const FParityNPC& Expected, float Tolerance = 0.01f)
{
    return Actual && Actual->RefKey == Expected.RefKey && Actual->Cell == Expected.Cell &&
        FMath::IsNearlyEqual(Actual->Health, Expected.Health) && Actual->bDead == Expected.bDead &&
        Actual->Transform.Equals(Expected.Transform, Tolerance);
}

const FParityNPC* SavedActor(const FParitySnapshot& Snapshot)
{
    return Snapshot.NPCs.FindByPredicate([](const FParityNPC& NPC) { return NPC.RefKey == RefKey; });
}

bool CorrectActor(const AParityPlacedActor* Actor)
{
    return IsValid(Actor) && Actor->bPersistenceBound && Actor->RefKey == RefKey &&
        Actor->BaseKey == BaseKey && Actor->SourceCellKey == SourceCell &&
        Actor->GetWorld() != nullptr && !Actor->IsActorBeingDestroyed();
}

AParityPlacedActor* MakeSameBaseControl(AParityPlayer& Player, const FTransform& SourceTransform)
{
    FTransform At = SourceTransform;
    At.AddToTranslation(FVector(2500, 0, 0));
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AParityPlacedActor* Control = Player.GetWorld()->SpawnActor<AParityPlacedActor>(AParityPlacedActor::StaticClass(), At, Params);
    if (Control) Control->ConfigureDiagnosticControl(DiagnosticControlRef, BaseKey, SourceCell, At, 91.f, false);
    return Control;
}

void DescribeActor(const JObject& Report, const TCHAR* Prefix, const AParityPlacedActor* Actor)
{
    const FString P(Prefix);
    Report->SetBoolField(P + TEXT("_present"), CorrectActor(Actor));
    if (!Actor) return;
    Report->SetStringField(P + TEXT("_ref_key"), Actor->RefKey);
    Report->SetStringField(P + TEXT("_base_key"), Actor->BaseKey);
    Report->SetStringField(P + TEXT("_cell_key"), Actor->SourceCellKey);
    Report->SetStringField(P + TEXT("_identity_kind"), Actor->IdentityKind);
    Report->SetStringField(P + TEXT("_class"), Actor->GetClass()->GetPathName());
    Report->SetNumberField(P + TEXT("_instance_unique_id"), Actor->GetUniqueID());
    Report->SetNumberField(P + TEXT("_diagnostic_health_field"), Actor->PersistedHealth);
    Report->SetBoolField(P + TEXT("_diagnostic_dead_field"), Actor->bDiagnosticDead);
    Report->SetArrayField(P + TEXT("_live_world_cm"), VectorJson(Actor->GetActorLocation()));
    Report->SetArrayField(P + TEXT("_live_rotation_degrees"), VectorJson(Actor->GetActorRotation().Euler()));
}

bool LoadSlotAndRestore(AParityPlayer& Player, int32 Slot)
{
    if (!Player.State()->LoadSlotIf(Slot, [&Player](const FParitySnapshot& Snapshot) {
        return Player.Scene->CanLoadSnapshotCell(Snapshot);
    })) return false;
    const FParitySnapshot Saved = Player.State()->GetSnapshot();
    if (!Player.Scene->CanLoadSnapshotCell(Saved)) return false;
    const FTransform Arrival = Player.Scene->LoadCell(Saved.PlayerCell, false);
    if (!Player.Scene->WasLastCellLoadSuccessful()) return false;
    Player.RestorePose(Saved.PlayerTransform);
    return Player.Scene->CurrentCellKey == Saved.PlayerCell && !Arrival.ContainsNaN();
}

bool SaveReport(const JObject& Report, const FString& Path, bool bPassed)
{
    Report->SetBoolField(TEXT("passed"), bPassed);
    Report->SetStringField(TEXT("claim_boundary"), TEXT("Fresh Ulfgar health uses the retail house observation. Subsequent trial changes to health, death state and pose exercise save restoration."));
    FString Json;
    FJsonSerializer::Serialize(Report, TJsonWriterFactory<>::Create(&Json));
    const bool bSaved = FFileHelper::SaveStringToFile(Json, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    FPlatformMisc::RequestExitWithStatus(false, bSaved && bPassed ? 0 : 3);
    return bSaved;
}
}

void RunParityPlacedActorScenario(AParityPlayer& Player, const FString& Phase, const FString& ReportFile)
{
    JObject Report = Object();
    Report->SetNumberField(TEXT("schema"), 1);
    Report->SetStringField(TEXT("phase"), Phase);
    Report->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString());
    Report->SetStringField(TEXT("save_dir"), FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()));
    Report->SetStringField(TEXT("source_ref"), RefKey);
    Report->SetStringField(TEXT("source_base"), BaseKey);
    Report->SetStringField(TEXT("source_cell"), SourceCell);
    bool bPassed = false;

    if (Phase == TEXT("actor-seed"))
    {
        Player.State()->NewGame();
        const bool bEntered = Player.Travel(PlayerCell);
        AParityPlacedActor* Actor = Player.Scene->FindPlacedActor(RefKey);
        const bool bFound = CorrectActor(Actor);
        const bool bSourcePose = bFound && Actor->GetActorLocation().Equals(Actor->InitialSourceTransform.GetLocation(), 0.01f);
        DescribeActor(Report, TEXT("fresh_actor"), Actor);
        const bool bFreshHealth = bFound && Actor->PersistedHealth == 86.f && !Actor->bDiagnosticDead;
        Report->SetBoolField(TEXT("fresh_health_matches_selected_retail_actor"), bFreshHealth);
        bool bIdentityChecked = false;
        if (Actor)
        {
            FParityNPC Record = Actor->CapturePersistenceRecord();
            const bool bBaseCaptured = Record.BaseKey == BaseKey;
            Record.BaseKey.Empty();
            const bool bLegacyRestores = Actor->ApplyPersistenceRecord(Record);
            Record.BaseKey = TEXT("Oblivion.esm:01559E");
            Record.Health = 1.f;
            bIdentityChecked = bBaseCaptured && bLegacyRestores &&
                !Actor->ApplyPersistenceRecord(Record) && Actor->PersistedHealth == 86.f;
            FTransform A = Actor->InitialSourceTransform;
            A.AddToTranslation(FVector(17, -9, 4));
            Actor->ApplyDiagnosticState(63.5f, false, A);
        }
        const bool bSavedA = bEntered && bSourcePose && bFound && Player.State()->SaveSlot(1);
        const FParityNPC* Stored = SavedActor(Player.State()->GetSnapshot());
        const bool bSnapshotA = Stored && Stored->Cell == SourceCell && Stored->Health == 63.5f &&
            !Stored->bDead && Stored->Transform.GetLocation().Equals(Actor->GetActorLocation(), 0.01f);
        DescribeActor(Report, TEXT("live_actor_before_save"), Actor);
        Report->SetBoolField(TEXT("entered_supported_source_cell"), bEntered);
        Report->SetBoolField(TEXT("source_identity_and_actual_actor_instance"), bFound);
        Report->SetBoolField(TEXT("source_placement_transform_matches"), bSourcePose);
        Report->SetBoolField(TEXT("diagnostic_slot_a_saved"), bSavedA && bSnapshotA);
        Report->SetBoolField(TEXT("slot_a_values_are_diagnostic_only"), true);
        Report->SetBoolField(TEXT("retained_legacy_ref_and_rejected_wrong_base"), bIdentityChecked);
        bPassed = bEntered && bFound && bSourcePose && bFreshHealth && bIdentityChecked && bSavedA && bSnapshotA;
    }
    else if (Phase == TEXT("actor-branch"))
    {
        const bool bLoaded = LoadSlotAndRestore(Player, 1);
        AParityPlacedActor* Actor = Player.Scene->FindPlacedActor(RefKey);
        const FParityNPC* LoadedA = SavedActor(Player.State()->GetSnapshot());
        const bool bAVisible = bLoaded && CorrectActor(Actor) && LoadedA &&
            Actor->MatchesDiagnosticState(63.5f, false, LoadedA->Transform, 0.01f);
        AParityPlacedActor* Control = Actor ? MakeSameBaseControl(Player, Actor->InitialSourceTransform) : nullptr;
        const FTransform ControlPose = Control ? Control->GetActorTransform() : FTransform::Identity;
        if (Actor)
        {
            FTransform B = Actor->InitialSourceTransform;
            B.AddToTranslation(FVector(-12, 31, 6));
            Actor->ApplyDiagnosticState(17.25f, true, B);
        }
        const bool bSavedB = Actor && bAVisible && Player.State()->SaveSlot(2);
        const FParityNPC* LoadedB = SavedActor(Player.State()->GetSnapshot());
        const bool bSnapshotB = LoadedB && LoadedB->RefKey == RefKey && LoadedB->Cell == SourceCell &&
            LoadedB->Health == 17.25f && LoadedB->bDead;
        const bool bControlUnchanged = IsValid(Control) && Control->RefKey == DiagnosticControlRef &&
            Control->BaseKey == BaseKey && !Control->bPersistenceBound &&
            Control->MatchesDiagnosticState(91.f, false, ControlPose, 0.01f);
        DescribeActor(Report, TEXT("live_actor_after_slot_a_load_and_slot_b_change"), Actor);
        Report->SetBoolField(TEXT("slot_a_loaded_as_actual_actor"), bAVisible);
        Report->SetBoolField(TEXT("diagnostic_slot_b_saved"), bSavedB && bSnapshotB);
        Report->SetBoolField(TEXT("same_base_unregistered_control_unchanged"), bControlUnchanged);
        Report->SetStringField(TEXT("same_base_control_scope"), TEXT("Synthetic test actor with Ulfgar's base key and a distinct diagnostic ref; no source placement or retail NPC is claimed."));
        bPassed = bAVisible && bSavedB && bSnapshotB && bControlUnchanged;
    }
    else if (Phase == TEXT("actor-title-a") || Phase == TEXT("actor-ingame-b"))
    {
        const bool bTitleMenu = Phase == TEXT("actor-title-a");
        const int32 Slot = bTitleMenu ? 1 : 2;
        const float ExpectedHealth = bTitleMenu ? 63.5f : 17.25f;
        const bool bExpectedDead = !bTitleMenu;
        const UParitySaveGame* ExpectedSlot = Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(
            *FString::Printf(TEXT("OblivionParitySlot%d"), Slot), 0));
        const FParityNPC* ExpectedRecord = ExpectedSlot ? SavedActor(ExpectedSlot->Snapshot) : nullptr;
        FParityNPC Expected = ExpectedRecord ? *ExpectedRecord : FParityNPC();
        const bool bSavedRecordCorrect = ExpectedRecord && ExpectedRecord->Cell == SourceCell &&
            FMath::IsNearlyEqual(ExpectedRecord->Health, ExpectedHealth) && ExpectedRecord->bDead == bExpectedDead;
        const FUISelectionResult UI = LoadSlotThroughOrdinaryUI(Player, Slot, bTitleMenu);
        AParityPlacedActor* Actor = Player.Scene->FindPlacedActor(RefKey);
        const FParityNPC* LoadedRecord = SavedActor(Player.State()->GetSnapshot());
        const bool bActorRestored = UI.bConfirmed && bSavedRecordCorrect && CorrectActor(Actor) &&
            SameActorRecord(LoadedRecord, Expected) &&
            Actor->MatchesDiagnosticState(ExpectedHealth, bExpectedDead, Expected.Transform, 0.01f) &&
            Player.Scene->CurrentCellKey == Player.State()->GetSnapshot().PlayerCell;
        DescribeActor(Report, TEXT("live_actor_after_ordinary_ui_fresh_process_load"), Actor);
        Report->SetNumberField(TEXT("selected_slot"), Slot);
        Report->SetStringField(TEXT("ordinary_ui_path"), bTitleMenu ? TEXT("title load menu Select -> slot -> Confirm Yes") : TEXT("in-game load menu Select -> slot -> Confirm Yes"));
        Report->SetBoolField(TEXT("opened_ordinary_load_menu"), UI.bOpenedMenu);
        Report->SetBoolField(TEXT("selected_load_action"), UI.bSelectedLoad);
        Report->SetBoolField(TEXT("selected_distinguishable_slot"), UI.bSelectedSlot && Player.SelectedSlot == Slot);
        Report->SetBoolField(TEXT("opened_yes_no_confirmation"), UI.bOpenedConfirmation);
        Report->SetBoolField(TEXT("explicitly_selected_yes"), UI.bSelectedYes);
        Report->SetBoolField(TEXT("confirm_loaded_selected_slot"), UI.bConfirmed && Player.LoadedSlot == Slot);
        Report->SetBoolField(TEXT("saved_slot_record_is_distinguishable"), bSavedRecordCorrect);
        Report->SetBoolField(TEXT("loaded_record_applied_to_live_actor_instance"), bActorRestored);
        Report->SetStringField(TEXT("fresh_process_claim"), TEXT("This report is written by a separately launched packaged Shipping process using the ordinary title or in-game load page, explicit slot selection and Confirm Yes; the actor object id is runtime-local and source ref key is stable."));
        bPassed = UI.bOpenedMenu && UI.bSelectedLoad && UI.bSelectedSlot && UI.bOpenedConfirmation &&
            UI.bSelectedYes && UI.bConfirmed && bSavedRecordCorrect && bActorRestored;
    }
    else if (Phase == TEXT("actor-restore-a") || Phase == TEXT("actor-restore-b"))
    {
        const int32 Slot = Phase == TEXT("actor-restore-a") ? 1 : 2;
        AParityPlacedActor* Control = MakeSameBaseControl(Player, FTransform::Identity);
        const FTransform ControlPose = Control ? Control->GetActorTransform() : FTransform::Identity;
        const bool bLoaded = LoadSlotAndRestore(Player, Slot);
        AParityPlacedActor* Actor = Player.Scene->FindPlacedActor(RefKey);
        const FParityNPC* Saved = SavedActor(Player.State()->GetSnapshot());
        const float ExpectedHealth = Slot == 1 ? 63.5f : 17.25f;
        const bool bExpectedDead = Slot == 2;
        const bool bActorRestored = bLoaded && CorrectActor(Actor) && Saved &&
            Saved->Cell == SourceCell && Saved->Health == ExpectedHealth && Saved->bDead == bExpectedDead &&
            Actor->MatchesDiagnosticState(ExpectedHealth, bExpectedDead, Saved->Transform, 0.01f);
        const bool bControlUnchanged = IsValid(Control) && Control->RefKey == DiagnosticControlRef &&
            Control->BaseKey == BaseKey && !Control->bPersistenceBound &&
            Control->MatchesDiagnosticState(91.f, false, ControlPose, 0.01f);
        DescribeActor(Report, TEXT("live_actor_after_fresh_process_load"), Actor);
        Report->SetNumberField(TEXT("loaded_slot"), Slot);
        Report->SetBoolField(TEXT("loaded_saved_record_matches"), Saved != nullptr && Saved->Health == ExpectedHealth && Saved->bDead == bExpectedDead);
        Report->SetBoolField(TEXT("loaded_record_applied_to_actual_actor_instance"), bActorRestored);
        Report->SetBoolField(TEXT("same_base_control_unchanged_by_ref_key_restore"), bControlUnchanged);
        Report->SetStringField(TEXT("fresh_process_claim"), TEXT("This report is written by a separately launched packaged Shipping process; the actor object id is runtime-local and the stable identity is the source ref key."));
        bPassed = bActorRestored && bControlUnchanged;
    }
    else if (Phase == TEXT("actor-unsaved"))
    {
        const bool bLoaded = LoadSlotAndRestore(Player, 1);
        AParityPlacedActor* Actor = Player.Scene->FindPlacedActor(RefKey);
        const FParityNPC* SavedA = SavedActor(Player.State()->GetSnapshot());
        const bool bAVisible = bLoaded && CorrectActor(Actor) && SavedA &&
            Actor->MatchesDiagnosticState(63.5f, false, SavedA->Transform, 0.01f);
        AParityPlacedActor* Control = Actor ? MakeSameBaseControl(Player, Actor->InitialSourceTransform) : nullptr;
        const FTransform ControlPose = Control ? Control->GetActorTransform() : FTransform::Identity;
        FTransform C = FTransform::Identity;
        if (Actor)
        {
            C = Actor->InitialSourceTransform;
            C.AddToTranslation(FVector(61, 7, 9));
            Actor->ApplyDiagnosticState(8.75f, false, C);
        }
        const bool bTraveledAway = bAVisible && Player.Travel(TEXT("0002C1C1"));
        const bool bReturned = bTraveledAway && Player.Travel(PlayerCell);
        Actor = Player.Scene->FindPlacedActor(RefKey);
        const bool bUnsavedCInLiveActor = bReturned && CorrectActor(Actor) &&
            Actor->MatchesDiagnosticState(8.75f, false, C, 0.01f);
        Player.OpenPage(EParityPage::Load);
        const bool bOpenedNoDialog = Player.Page == EParityPage::Load;
        const bool bSelectedNoSlot = Player.SelectSlot(1);
        const bool bPromptedNo = bOpenedNoDialog && bSelectedNoSlot && Player.Confirm() &&
            Player.Page == EParityPage::LoadConfirm && Player.SelectLoadConfirmationChoice(2) && Player.Confirm();
        const bool bNoPreservedActor = bPromptedNo && CorrectActor(Actor) &&
            Actor->MatchesDiagnosticState(8.75f, false, C, 0.01f);
        const bool bOpenedEscapeDialog = Player.SelectSlot(1) && Player.Confirm() && Player.Page == EParityPage::LoadConfirm;
        if (bOpenedEscapeDialog) Player.Cancel();
        const bool bEscapePreservedActor = bOpenedEscapeDialog && Player.Page == EParityPage::Load &&
            CorrectActor(Actor) && Actor->MatchesDiagnosticState(8.75f, false, C, 0.01f);
        const bool bControlUnchanged = IsValid(Control) && Control->RefKey == DiagnosticControlRef &&
            Control->MatchesDiagnosticState(91.f, false, ControlPose, 0.01f);
        DescribeActor(Report, TEXT("live_actor_after_unsaved_cell_round_trip_and_cancels"), Actor);
        Report->SetBoolField(TEXT("slot_a_loaded_before_unsaved_change"), bAVisible);
        Report->SetBoolField(TEXT("cell_travel_round_trip_kept_unsaved_live_change"), bUnsavedCInLiveActor);
        Report->SetBoolField(TEXT("load_confirmation_no_preserved_current_actor"), bNoPreservedActor);
        Report->SetBoolField(TEXT("load_confirmation_escape_preserved_current_actor"), bEscapePreservedActor);
        Report->SetBoolField(TEXT("same_base_control_unchanged_across_travel"), bControlUnchanged);
        Report->SetStringField(TEXT("unsaved_change_scope"), TEXT("Synthetic diagnostic fields were changed in memory and captured only into the current snapshot on cell travel; no SaveSlot call was made."));
        bPassed = bAVisible && bUnsavedCInLiveActor && bNoPreservedActor && bEscapePreservedActor && bControlUnchanged;
    }
    else if (Phase == TEXT("actor-invalid"))
    {
        Player.State()->NewGame();
        const bool bEntered = Player.Travel(PlayerCell);
        AParityPlacedActor* Actor = Player.Scene->FindPlacedActor(RefKey);
        FTransform D = Actor ? Actor->InitialSourceTransform : FTransform::Identity;
        D.AddToTranslation(FVector(5, 0, 0));
        if (Actor) Actor->ApplyDiagnosticState(44.f, false, D);
        const bool bRegistered = Actor && Player.State()->SetNPC(Actor->CapturePersistenceRecord());
        FParityNPC MissingCell; MissingCell.RefKey = RefKey; MissingCell.Health = 55.f;
        const bool bMissingCellRejected = !Player.State()->SetNPC(MissingCell);
        FParityNPC WrongCell = MissingCell; WrongCell.Cell = TEXT("Oblivion.esm:035DB0");
        const bool bWrongCellRejected = !Player.State()->SetNPC(WrongCell);

        UParitySaveGame* Invalid = Cast<UParitySaveGame>(UGameplayStatics::CreateSaveGameObject(UParitySaveGame::StaticClass()));
        if (Invalid)
        {
            Invalid->Snapshot = Player.State()->GetSnapshot();
            FParityNPC InvalidActor = MissingCell;
            InvalidActor.Transform = D;
            InvalidActor.bDead = false;
            Invalid->Snapshot.NPCs.Add(InvalidActor);
            Invalid->Snapshot.PlayerCell = Player.Scene->CurrentCellKey;
            Invalid->Snapshot.PlayerTransform = FTransform::Identity;
            Invalid->Snapshot.Level = 1;
            Invalid->Snapshot.SkillSchemaVersion = 1;
            Invalid->Snapshot.Skills = UParityState::ObservedNewGameSkillRanks();
        }
        const bool bMalformedSlotWritten = Invalid && UGameplayStatics::SaveGameToSlot(Invalid, TEXT("OblivionParitySlot1"), 0);
        const FParitySnapshot BeforeLoad = Player.State()->GetSnapshot();
        const bool bBadLoadRejected = bMalformedSlotWritten && !Player.State()->LoadSlot(1);
        Actor = Player.Scene->FindPlacedActor(RefKey);
        const FParityNPC* Retained = SavedActor(Player.State()->GetSnapshot());
        const bool bLiveActorUnaffected = CorrectActor(Actor) && Actor->MatchesDiagnosticState(44.f, false, D, 0.01f);
        const bool bMemoryUnaffected = Retained && Retained->Cell == SourceCell && Retained->Health == 44.f &&
            Retained->Transform.GetLocation().Equals(BeforeLoad.NPCs[0].Transform.GetLocation(), 0.01f);
        DescribeActor(Report, TEXT("live_actor_after_invalid_save_rejection"), Actor);
        Report->SetBoolField(TEXT("entered_supported_source_cell"), bEntered);
        Report->SetBoolField(TEXT("valid_actor_record_registered"), bRegistered);
        Report->SetBoolField(TEXT("missing_source_cell_record_rejected"), bMissingCellRejected);
        Report->SetBoolField(TEXT("wrong_source_cell_record_rejected"), bWrongCellRejected);
        Report->SetBoolField(TEXT("synthetic_malformed_candidate_save_written"), bMalformedSlotWritten);
        Report->SetBoolField(TEXT("load_rejected_without_overwriting_live_actor"), bBadLoadRejected && bLiveActorUnaffected && bMemoryUnaffected);
        Report->SetStringField(TEXT("invalid_control_scope"), TEXT("The malformed slot was created only under this isolated candidate UserDir with Unreal SaveGame serialization; no stock save was read or changed."));
        bPassed = bEntered && bRegistered && bMissingCellRejected && bWrongCellRejected && bMalformedSlotWritten &&
            bBadLoadRejected && bLiveActorUnaffected && bMemoryUnaffected;
    }
    else if (Phase == TEXT("actor-capture-retry"))
    {
        Player.State()->NewGame();
        const bool bEntered = Player.Travel(PlayerCell);
        AParityPlacedActor* Actor = Player.Scene->FindPlacedActor(RefKey);
        FTransform ValidTransform = Actor ? Actor->InitialSourceTransform : FTransform::Identity;
        ValidTransform.AddToTranslation(FVector(20, 10, 5));
        if (Actor) Actor->ApplyDiagnosticState(52.5f, false, ValidTransform);
        const bool bInitialSave = Actor && Actor->CapturePersistenceRecord().Transform.IsValid() && Player.State()->SaveSlot(1);
        const FParityNPC* InitialRow = SavedActor(Player.State()->GetSnapshot());
        FParityNPC Expected = InitialRow ? *InitialRow : FParityNPC();
        const FString Slot1Before = SlotFileHash(1);

        const float NaN = std::numeric_limits<float>::quiet_NaN();
        FTransform InvalidCaptureTransform = Expected.Transform;
        FVector InvalidLocation = InvalidCaptureTransform.GetLocation();
        InvalidLocation.X = NaN;
        InvalidCaptureTransform.SetLocation(InvalidLocation);
        if (Actor) Actor->SetPersistenceTransformOverrideForScenario(InvalidCaptureTransform, true);
        const FParityNPC InvalidCapture = Actor ? Actor->CapturePersistenceRecord() : FParityNPC();
        const bool bInvalidCaptureObserved = Actor && InvalidCapture.Transform.GetLocation().ContainsNaN() &&
            !UParityState::IsValidPlacedNPCRecord(InvalidCapture);
        const bool bCaptureRejected = !Player.Scene->CapturePlacedActors();
        const FString PriorCell = Player.Scene->CurrentCellKey;
        const bool bTravelRejected = !Player.Travel(TEXT("0002C1C1"));
        const bool bSaveRejected = !Player.State()->SaveSlot(1);
        const FParityNPC* RetainedAfterInvalid = SavedActor(Player.State()->GetSnapshot());
        const bool bInvalidCapturePreservedLastValid = bInitialSave && bInvalidCaptureObserved && bCaptureRejected && bTravelRejected &&
            bSaveRejected && SlotFileHash(1) == Slot1Before && Player.Scene->CurrentCellKey == PriorCell &&
            Player.Scene->FindPlacedActor(RefKey) == Actor && SameActorRecord(RetainedAfterInvalid, Expected);

        if (Actor)
        {
            Actor->SetPersistenceTransformOverrideForScenario(FTransform::Identity, false);
            Actor->ApplyDiagnosticState(52.5f, false, Expected.Transform);
        }
        const bool bCaptureRepairValid = Actor && UParityState::IsValidPlacedNPCRecord(Actor->CapturePersistenceRecord());
        const bool bRetryTravelAway = bCaptureRepairValid && Player.Travel(TEXT("0002C1C1"));
        const FParityNPC* CapturedAfterRepair = SavedActor(Player.State()->GetSnapshot());
        const bool bRepairRetainedPriorState = bRetryTravelAway && SameActorRecord(CapturedAfterRepair, Expected);

        Player.Scene->SetSourcedActorFailureModeForScenario(1);
        const bool bMissingSourceRejected = !Player.Travel(PlayerCell);
        const FParityNPC* AfterMissingSource = SavedActor(Player.State()->GetSnapshot());
        const bool bMissingSourceKeptLastValid = Player.Scene->CurrentCellKey == TEXT("0002C1C1") &&
            SameActorRecord(AfterMissingSource, Expected);
        Player.Scene->SetSourcedActorFailureModeForScenario(2);
        const bool bSpawnRejected = !Player.Travel(PlayerCell);
        const FParityNPC* AfterSpawnFailure = SavedActor(Player.State()->GetSnapshot());
        const bool bSpawnFailureKeptLastValid = Player.Scene->CurrentCellKey == TEXT("0002C1C1") &&
            SameActorRecord(AfterSpawnFailure, Expected);
        const bool bSaveWithMissingActor = Player.State()->SaveSlot(2);
        const UParitySaveGame* Slot2 = Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(TEXT("OblivionParitySlot2"), 0));
        const FParityNPC* Slot2Actor = Slot2 ? Slot2->Snapshot.NPCs.FindByPredicate([](const FParityNPC& NPC) { return NPC.RefKey == RefKey; }) : nullptr;
        const bool bMissingActorDidNotEraseSavedRow = bSaveWithMissingActor && SameActorRecord(Slot2Actor, Expected) && SlotFileHash(1) == Slot1Before;

        Player.Scene->SetSourcedActorFailureModeForScenario(0);
        const bool bRetrySpawn = Player.Travel(PlayerCell);
        Actor = Player.Scene->FindPlacedActor(RefKey);
        const bool bRetryRestoredActor = bRetrySpawn && CorrectActor(Actor) && Actor->MatchesDiagnosticState(52.5f, false, Expected.Transform, 0.01f);
        DescribeActor(Report, TEXT("live_actor_after_capture_repair_and_spawn_retry"), Actor);
        Report->SetBoolField(TEXT("initial_valid_slot_a_saved"), bInitialSave);
        Report->SetBoolField(TEXT("nonfinite_capture_transform_rejected"), bInvalidCaptureObserved);
        Report->SetBoolField(TEXT("invalid_capture_rejected_without_cell_teardown_or_save_overwrite"), bInvalidCapturePreservedLastValid);
        Report->SetBoolField(TEXT("repair_then_travel_retry_succeeded"), bRetryTravelAway && bRepairRetainedPriorState);
        Report->SetBoolField(TEXT("missing_source_failure_rejected_before_cell_teardown"), bMissingSourceRejected && bMissingSourceKeptLastValid);
        Report->SetBoolField(TEXT("spawn_failure_rejected_before_cell_teardown"), bSpawnRejected && bSpawnFailureKeptLastValid);
        Report->SetBoolField(TEXT("missing_actor_save_kept_prior_valid_saved_record"), bMissingActorDidNotEraseSavedRow);
        Report->SetBoolField(TEXT("successful_spawn_retry_restored_actor_state"), bRetryRestoredActor);
        Report->SetBoolField(TEXT("slot2_save_succeeded_while_actor_was_not_spawned"), bSaveWithMissingActor);
        Report->SetBoolField(TEXT("slot2_readback_has_last_valid_actor_row"), Slot2Actor != nullptr);
        Report->SetBoolField(TEXT("slot2_readback_actor_matches_last_valid_state"), SameActorRecord(Slot2Actor, Expected));
        Report->SetBoolField(TEXT("slot1_bytes_unchanged_by_rejected_operations"), SlotFileHash(1) == Slot1Before);
        Report->SetStringField(TEXT("fault_injection_scope"), TEXT("Missing source, spawn rejection, and nonfinite transform are lane-only failure injections; the nonfinite transform is applied at the persistence capture boundary while the visible proxy remains at its last valid transform. Rejection must preserve the current cell and last valid saved actor row."));
        bPassed = bEntered && bInitialSave && bInvalidCaptureObserved && bInvalidCapturePreservedLastValid && bRetryTravelAway && bRepairRetainedPriorState &&
            bMissingSourceRejected && bMissingSourceKeptLastValid && bSpawnRejected && bSpawnFailureKeptLastValid &&
            bMissingActorDidNotEraseSavedRow && bRetryRestoredActor;
    }
    else
    {
        Report->SetStringField(TEXT("error"), TEXT("Unsupported actor scenario phase"));
    }

    SaveReport(Report, ReportFile, bPassed);
}
