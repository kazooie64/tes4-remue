#include "ParityGame.h"
#include "ParityAtlas.h"
#include "ParityState.h"
#include "ParityMovement.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/Canvas.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/FontFace.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "CanvasItem.h"
#include "ImageUtils.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/SlateFontInfo.h"
#include "Misc/Paths.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "Kismet/GameplayStatics.h"
#include "InputCoreTypes.h"
#include "ParityScenario.h"
#include "ParityPlacedActorScenario.h"
#include "ParityCensus.h"
#include "ParityProgressionScenario.h"
#include "ParitySkillScenario.h"
#include "ParityTraining.h"
#include "ParityPlayback.h"
#include "ParityPawnSlideScenario.h"
#include "ParityBookScenario.h"
#include "TimerManager.h"

static const TCHAR* LevelNames[] = { TEXT("Strength"), TEXT("Intelligence"), TEXT("Willpower"), TEXT("Agility"), TEXT("Speed"), TEXT("Endurance"), TEXT("Personality"), TEXT("Luck") };

AParityPlayer::AParityPlayer(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer.SetDefaultSubobjectClass<UParityMovement>(ACharacter::CharacterMovementComponentName))
{
    GetCapsuleComponent()->InitCapsuleSize(30.f, 90.f);
    Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Eyes"));
    Camera->SetupAttachment(GetCapsuleComponent());
    Camera->SetRelativeLocation(FVector(0, 0, 60));
    Camera->bUsePawnControlRotation = true;
    UPointLightComponent* Fill = CreateDefaultSubobject<UPointLightComponent>(TEXT("Inspection light"));
    Fill->SetupAttachment(Camera);
    Fill->bUseInverseSquaredFalloff=false;
    Fill->SetIntensity(3.f);
    Fill->SetLightFalloffExponent(1.f);
    Fill->SetAttenuationRadius(2200.f);
    Fill->SetCastShadows(false);
    bUseControllerRotationYaw = true;
    // The current standalone scenario starts with the archived Adrian player.
    CastChecked<UParityMovement>(GetCharacterMovement())->ConfigureArmedRunner(30.f,18.f,86.5f);
}

UParityState* AParityPlayer::State() const { return GetGameInstance()->GetSubsystem<UParityState>(); }

void AParityPlayer::InitializeSession()
{
    if (Scene) return;
    Scene = GetWorld()->SpawnActor<AParityWorld>();
    Travel(TEXT("0002C1C1"));
    FString Phase, Report;
    const bool bScenarioRequested=FParse::Value(FCommandLine::Get(),TEXT("ParityScenario="),Phase);
    if (!bScenarioRequested) {
        OpenPage(EParityPage::Title);
        return;
    }
    if (Phase==TEXT("pawn-slide-controls") && FParse::Value(FCommandLine::Get(),TEXT("ParityReport="),Report) && !Report.IsEmpty()) {
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle,FTimerDelegate::CreateWeakLambda(this,[this, Report]{
            RunParityPawnSlideControls(*this,Report);
        }),0.4f,false);
        return;
    }
    if (Phase==TEXT("titlecontinue") || Phase==TEXT("titlelegacycontinue") || Phase==TEXT("titleempty") ||
        Phase==TEXT("titlecorruptcontinue") || Phase==TEXT("aloys-title-clock"))
        OpenPage(EParityPage::Title);
    if(FParse::Value(FCommandLine::Get(),TEXT("ParityReport="),Report) && !Report.IsEmpty()) {
        if(Phase==TEXT("route") || Phase==TEXT("route-response") || Phase==TEXT("route-timeline") || Phase==TEXT("visual") || Phase==TEXT("walkdoors") || Phase==TEXT("landwalk") || Phase==TEXT("landload") || Phase==TEXT("waterfront") || Phase==TEXT("waterfront-negative") || Phase.StartsWith(TEXT("bed-"))) {
            GetWorld()->SpawnActor<AParityPlayback>()->BeginPlayback(*this,Phase,Report);
            return;
        }
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle,FTimerDelegate::CreateWeakLambda(this,[this, Phase, Report]{
            if(Phase.StartsWith(TEXT("books-"))) { RunParityBookScenario(*this,Phase,Report); return; }
            if(Phase.StartsWith(TEXT("skills-"))) { RunParitySkillsScenario(*this,Phase,Report); return; }
            if(Phase==TEXT("training-world-write") || Phase==TEXT("training-world-read")) { RunParityTrainingWorldScenario(*this,Phase,Report); return; }
            if(Phase==TEXT("training-controls")) { RunParityTrainingScenario(*this,Phase,Report); return; }
            if(Phase.StartsWith(TEXT("savewriter"))) { RunParitySaveWriterScenario(*this,Phase,Report); return; }
            if(Phase.StartsWith(TEXT("progress"))) { RunParityProgressionScenario(*this,Phase,Report); return; }
            if(Phase.StartsWith(TEXT("actor-"))) { RunParityPlacedActorScenario(*this,Phase,Report); return; }
            if(Phase.StartsWith(TEXT("aloys-"))) { if(Scene) Scene->RunAloysScheduleScenario(Phase,Report); return; }
            if(Phase==TEXT("census")) RunParityCensus(*this,Report);
            else RunParityScenario(*this,Phase,Report);
        }),0.4f,false);
    }
}

void AParityPlayer::RestorePose(const FTransform& Transform)
{
    SetActorLocationAndRotation(Transform.GetLocation(), FRotator(0,Transform.Rotator().Yaw,0), false, nullptr, ETeleportType::TeleportPhysics);
    GetCharacterMovement()->StopMovementImmediately();
    if (Controller) Controller->SetControlRotation(Transform.Rotator());
}

bool AParityPlayer::Travel(const FString& Cell)
{
    if (!Scene || !Scene->CanLoadCell(Cell)) return false;
    const FTransform Arrival = Scene->LoadCell(Cell);
    if (!Scene->WasLastCellLoadSuccessful()) return false;
    RestorePose(Arrival);
    State()->SetPlayer(Cell, FTransform(GetControlRotation(), GetActorLocation()));
    return true;
}

bool AParityPlayer::LoadSlotAndApply(int32 Slot)
{
    if (!Scene || !State()) return false;
    const FParitySnapshot BeforeLoad = State()->GetSnapshot();
    if (!State()->LoadSlotIf(Slot, [this](const FParitySnapshot& Snapshot) { return Scene->CanLoadSnapshotCell(Snapshot); }))
        return false;
    const FParitySnapshot Saved = State()->GetSnapshot();
    const FTransform Arrival = Scene->LoadCell(Saved.PlayerCell, false);
    if (!Scene->WasLastCellLoadSuccessful())
    {
        State()->RestoreSnapshotAfterRejectedLoad(BeforeLoad);
        return false;
    }
    RestorePose(Saved.PlayerTransform);
    return true;
}

void AParityPlayer::SetupPlayerInputComponent(UInputComponent* Input)
{
    Super::SetupPlayerInputComponent(Input);
    Input->BindAxis("Forward", this, &AParityPlayer::Forward);
    Input->BindAxis("Strafe", this, &AParityPlayer::Strafe);
    Input->BindAxis("Turn", this, &AParityPlayer::Turn);
    Input->BindAxis("Look", this, &AParityPlayer::Look);
    Input->BindKey(EKeys::E, IE_Pressed, this, &AParityPlayer::Activate);
    Input->BindKey(EKeys::SpaceBar, IE_Pressed, this, &AParityPlayer::StartJump);
    Input->BindKey(EKeys::SpaceBar, IE_Released, this, &ACharacter::StopJumping);
    Input->BindKey(EKeys::Tab, IE_Pressed, this, &AParityPlayer::Menu);
    Input->BindKey(EKeys::Escape, IE_Pressed, this, &AParityPlayer::Cancel);
    Input->BindKey(EKeys::J, IE_Pressed, this, &AParityPlayer::Journal);
    Input->BindKey(EKeys::One, IE_Pressed, this, &AParityPlayer::One);
    Input->BindKey(EKeys::Two, IE_Pressed, this, &AParityPlayer::Two);
    Input->BindKey(EKeys::Three, IE_Pressed, this, &AParityPlayer::Three);
    Input->BindKey(EKeys::Four, IE_Pressed, this, &AParityPlayer::Four);
    Input->BindKey(EKeys::Five, IE_Pressed, this, &AParityPlayer::Five);
    Input->BindKey(EKeys::Six, IE_Pressed, this, &AParityPlayer::Six);
    Input->BindKey(EKeys::Seven, IE_Pressed, this, &AParityPlayer::Seven);
    Input->BindKey(EKeys::Eight, IE_Pressed, this, &AParityPlayer::Eight);
    Input->BindKey(EKeys::Nine, IE_Pressed, this, &AParityPlayer::Nine);
    Input->BindKey(EKeys::Zero, IE_Pressed, this, &AParityPlayer::Zero);
    auto BindLoadChoice = [this, Input](const FKey& Key, int32 Number) {
        FInputKeyBinding Binding(FInputChord(Key, false, false, false, false), IE_Pressed);
        Binding.KeyDelegate.GetDelegateForManualSet().BindWeakLambda(this, [this, Number] {
            if (Page == EParityPage::LoadConfirm || Page == EParityPage::TitleLoadConfirm)
                SelectLoadConfirmationChoice(Number);
        });
        Input->KeyBindings.Add(MoveTemp(Binding));
    };
    BindLoadChoice(EKeys::Left, 1);
    BindLoadChoice(EKeys::Right, 2);
    auto BindTitleSlotStep = [this, Input](const FKey& Key, int32 Delta) {
        FInputKeyBinding Binding(FInputChord(Key, false, false, false, false), IE_Pressed);
        Binding.KeyDelegate.GetDelegateForManualSet().BindWeakLambda(this, [this, Delta] {
            if (Page == EParityPage::Title) MoveTitleOption(Delta);
            else if (Page == EParityPage::TitleLoad) MoveTitleSlot(Delta);
        });
        Input->KeyBindings.Add(MoveTemp(Binding));
    };
    BindTitleSlotStep(EKeys::Up, -1);
    BindTitleSlotStep(EKeys::Down, 1);
    Input->BindKey(EKeys::Equals, IE_Pressed, this, &AParityPlayer::AddAttribute);
    Input->BindKey(EKeys::Hyphen, IE_Pressed, this, &AParityPlayer::RemoveAttribute);
    Input->BindKey(EKeys::Enter, IE_Pressed, this, &AParityPlayer::Enter);
}
void AParityPlayer::Forward(float V) { if (Page==EParityPage::Play) AddMovementInput(GetActorForwardVector(), V); }
void AParityPlayer::Strafe(float V) { if (Page==EParityPage::Play) AddMovementInput(GetActorRightVector(), V); }
void AParityPlayer::Turn(float V) { if (Page==EParityPage::Play) AddControllerYawInput(V); }
void AParityPlayer::Look(float V) { if (Page==EParityPage::Play) AddControllerPitchInput(V); }
void AParityPlayer::StartJump() { if (Page==EParityPage::Play) Jump(); }
void AParityPlayer::Activate() { Use(); }
void AParityPlayer::Menu() { if(Page==EParityPage::Play) OpenPage(EParityPage::Menu); else Cancel(); }
void AParityPlayer::Journal()
{
    if (Page==EParityPage::Journal) Cancel();
    else if (Page==EParityPage::Play) OpenPage(EParityPage::Journal);
}
void AParityPlayer::One() { Choose(1); }
void AParityPlayer::Two() { Choose(2); }
void AParityPlayer::Three() { Choose(3); }
void AParityPlayer::Four() { Choose(4); }
void AParityPlayer::Five() { Choose(5); }
void AParityPlayer::Six() { Choose(6); }
void AParityPlayer::Seven() { Choose(7); }
void AParityPlayer::Eight() { Choose(8); }
void AParityPlayer::Nine() { Choose(9); }
void AParityPlayer::Zero() { Choose(0); }
void AParityPlayer::AddAttribute() { if(Page==EParityPage::LevelUp) State()->AdjustLevelAttribute(LevelNames[SelectedAttribute],1); }
void AParityPlayer::RemoveAttribute() { if(Page==EParityPage::LevelUp) State()->AdjustLevelAttribute(LevelNames[SelectedAttribute],-1); }
void AParityPlayer::Enter() { Confirm(); }
void AParityPlayer::OpenPage(EParityPage Next)
{
    if (Next!=EParityPage::Conversation && Next!=EParityPage::Training) { ActiveTrainingRefKey.Empty(); ActiveTrainingCellKey.Empty(); ConversationSpeaker.Empty(); }
    Page=Next;
    if (Next==EParityPage::Save || Next==EParityPage::Load || Next==EParityPage::TitleLoad)
        SelectedSlot=LoadedSlot ? LoadedSlot : 1;
    if (Next==EParityPage::Title) TitleOption=0;
    Status.Empty();
}
void AParityPlayer::Cancel()
{
    if (Page==EParityPage::Book) { CloseBook(); return; }
    if (Page==EParityPage::Conversation || Page==EParityPage::Training) { ActiveTrainingRefKey.Empty(); ActiveTrainingCellKey.Empty(); OpenPage(EParityPage::Play); return; }
    if (Page == EParityPage::LoadConfirm) { Page = EParityPage::Load; Status.Empty(); return; }
    if (Page == EParityPage::TitleLoadConfirm) { Page = EParityPage::TitleLoad; Status.Empty(); return; }
    if (Page == EParityPage::TitleLoad) { Page = EParityPage::Title; TitleOption=2; Status.Empty(); return; }
    if (Page == EParityPage::Title) return;
    if (Page == EParityPage::LevelUp) State()->CancelRestLevelUp();
    if (Page == EParityPage::Play) OpenPage(EParityPage::Menu);
    else if (Page == EParityPage::Load || Page == EParityPage::Save || Page == EParityPage::Travel || Page == EParityPage::Skills) OpenPage(EParityPage::Menu);
    else OpenPage(EParityPage::Play);
}
void AParityPlayer::Choose(int32 Number)
{
    if(Page==EParityPage::Title) { SelectTitleOption(Number); return; }
    if(Page==EParityPage::LevelUp) { if(Number>=1 && Number<=8) SelectedAttribute=Number-1; return; }
    if(Page==EParityPage::Conversation) {
        if (Number!=1 || !Scene) return;
        FParityTrainingOffer Offer;
        FString Error;
        if (!FParityTrainingData::LoadRohssanArmorerOffer(Offer,Error)) { Status=Error; return; }
        const TArray<FParityTarget> Targets=Scene->GetTargets();
        const FParityTarget* Target=Targets.FindByPredicate([this](const FParityTarget& T){
            return T.RefKey==ActiveTrainingRefKey && T.Action==TEXT("Talk") && T.BaseKey==TEXT("Oblivion.esm:01C14C");
        });
        if (ActiveTrainingCellKey!=Scene->CurrentCellKey || !Target ||
            !FParityTrainingData::CanOpenRohssanOfferFromTalkTarget(Offer,Scene->CurrentCellKey,
                Target->Action,Target->RefKey,Target->BaseKey,Error))
        { Status=Error.IsEmpty()?TEXT("Rohssan is no longer available"):Error; return; }
        OpenPage(EParityPage::Training);
    }
    else if(Page==EParityPage::Menu) {
        if(Number==1) OpenPage(EParityPage::Save);
        if(Number==2) OpenPage(EParityPage::Load);
        if(Number==3) OpenPage(EParityPage::Journal);
        if(Number==4) OpenPage(EParityPage::Travel);
        if(Number==5) OpenPage(EParityPage::Skills);
    } else if(Page==EParityPage::Save || Page==EParityPage::Load || Page==EParityPage::TitleLoad) SelectSlot(Number);
    else if(Page==EParityPage::LoadConfirm || Page==EParityPage::TitleLoadConfirm) SelectLoadConfirmationChoice(Number);
    else if(Page==EParityPage::Travel) {
        if(Number==0) { if(Travel(TEXT("Atlas:Oblivion.esm:005F4E"))) OpenPage(EParityPage::Play); return; }
        if(Number==6) { AtlasCells=FParityAtlas::Cells(); const int32 Market=AtlasCells.IndexOfByKey(TEXT("Oblivion.esm:01BD20")); AtlasIndex=Market==INDEX_NONE?0:Market; OpenPage(EParityPage::Atlas); return; }
        if(Number==9) { if(Travel(TEXT("TamrielLandscape"))) OpenPage(EParityPage::Play); return; }
        if(Number==7 || Number==8) {
            const TCHAR* Cell=Number==7?TEXT("Atlas:Oblivion.esm:035DB0"):TEXT("Atlas:Oblivion.esm:003AAF");
            if(Travel(Cell)) OpenPage(EParityPage::Play);
            return;
        }
        static const TCHAR* Cells[]={TEXT("0002C1C1"),TEXT("ElvenGardensStreet"),TEXT("Oblivion.esm:0560A4"),TEXT("DLCBattlehornCastle.esp:00131F"),TEXT("MuseumInspection")};
        if(Number>=1 && Number<=UE_ARRAY_COUNT(Cells) && Travel(Cells[Number-1])) OpenPage(EParityPage::Play);
    } else if(Page==EParityPage::Atlas && !AtlasCells.IsEmpty()) {
        if(Number==1 || Number==2) AtlasIndex=FMath::Clamp(AtlasIndex+(Number==1?-1:1),0,AtlasCells.Num()-1);
        if(Number==3 || Number==4) AtlasIndex=FMath::Clamp(AtlasIndex+(Number==3?-20:20),0,AtlasCells.Num()-1);
    }
}
bool AParityPlayer::SelectSlot(int32 Number)
{
    if ((Page!=EParityPage::Save && Page!=EParityPage::Load && Page!=EParityPage::TitleLoad) || Number<1 || Number>2) return false;
    SelectedSlot=Number; return true;
}
bool AParityPlayer::SelectLoadConfirmationChoice(int32 Number)
{
    if (Number < 1 || Number > 2) return false;
    if (Page == EParityPage::LoadConfirm) { LoadConfirmChoice = Number - 1; return true; }
    if (Page == EParityPage::TitleLoadConfirm) { TitleLoadConfirmChoice = Number - 1; return true; }
    return false;
}
bool AParityPlayer::SelectTitleOption(int32 Number)
{
    if (Page != EParityPage::Title || Number < 1 || Number > 3) return false;
    TitleOption = Number - 1;
    return true;
}
bool AParityPlayer::MoveTitleOption(int32 Delta)
{
    if (Page != EParityPage::Title || Delta == 0) return false;
    TitleOption = (TitleOption + Delta + 3) % 3;
    return true;
}
bool AParityPlayer::MoveTitleSlot(int32 Delta)
{
    if (Page != EParityPage::TitleLoad || Delta == 0) return false;
    SelectedSlot = FMath::Clamp(SelectedSlot + Delta, 1, 2);
    return true;
}
FString AParityPlayer::LoadConfirmationText() const
{
    if (Page == EParityPage::TitleLoadConfirm) return TEXT("Are you sure you want to load this game?");
    if (Page == EParityPage::LoadConfirm) return TEXT("Are you sure you want to load this game? All unsaved progress will be lost.");
    return FString();
}
bool AParityPlayer::Confirm()
{
    if (!Scene) return false;
    if (Page==EParityPage::Training) {
        FParityTrainingOffer Offer;
        FString Error;
        if (!FParityTrainingData::LoadRohssanArmorerOffer(Offer,Error)) { Status=Error; return false; }
        const TArray<FParityTarget> Targets=Scene->GetTargets();
        const FParityTarget* ActiveTarget=Targets.FindByPredicate([this](const FParityTarget& T){
            return T.RefKey==ActiveTrainingRefKey && T.Action==TEXT("Talk") && T.BaseKey==TEXT("Oblivion.esm:01C14C");
        });
        if (ActiveTrainingCellKey!=Scene->CurrentCellKey || !ActiveTarget ||
            !FParityTrainingData::CanOpenRohssanOfferFromTalkTarget(Offer,Scene->CurrentCellKey,
                ActiveTarget->Action,ActiveTarget->RefKey,ActiveTarget->BaseKey,Error))
        { Status=Error.IsEmpty()?TEXT("Rohssan is no longer available"):Error; return false; }
        FParityTrainingEvaluation Before;
        if (!State()->PurchaseTrainingOffer(Offer,Before)) { Status=Before.Reason; return false; }
        const FParityTrainingEvaluation After=State()->EvaluateTrainingOffer(Offer);
        Status=FString::Printf(TEXT("Training complete: Armorer %d, %d gold, %d/5 lessons used"),
            After.SkillRank,After.Gold,After.LessonsUsed);
        return true;
    }
    if (Page == EParityPage::Title) {
        if (TitleOption == 0) {
            const int32 Newest=State()->NewestPlayableSlot([this](const FParitySnapshot& S){return Scene->CanLoadSnapshotCell(S);});
            if (Newest==0 || !LoadSlotAndApply(Newest)) {
                Status=TEXT("No playable saved game"); return false;
            }
            SelectedSlot=Newest; LoadedSlot=Newest; Page=EParityPage::Play; Status.Empty(); return true;
        }
        if (TitleOption == 1) {
            State()->NewGame();
            if (!Travel(TEXT("0002C1C1"))) { Status=TEXT("Start location unavailable"); return false; }
            LoadedSlot=0; Page=EParityPage::Play; Status.Empty(); return true;
        }
        if (TitleOption == 2) { OpenPage(EParityPage::TitleLoad); return true; }
        return false;
    }
    if (Page == EParityPage::TitleLoad) {
        if (!State()->SlotExists(SelectedSlot)) { Status=TEXT("This slot is empty"); return false; }
        // Match the observed title load confirmation default: Yes is selected on entry.
        TitleLoadConfirmChoice=0;
        Page=EParityPage::TitleLoadConfirm; Status.Empty(); return true;
    }
    if (Page == EParityPage::TitleLoadConfirm) {
        if (TitleLoadConfirmChoice != 0) { Page=EParityPage::TitleLoad; Status.Empty(); return true; }
        if (!LoadSlotAndApply(SelectedSlot)) {
            Page=EParityPage::TitleLoad; Status=TEXT("This slot has no playable save"); return false;
        }
        LoadedSlot=SelectedSlot; Page=EParityPage::Play; Status.Empty(); return true;
    }
    if(Page==EParityPage::LevelUp) {
        if(!State()->ConfirmRestLevelUp()) { Status=TEXT("Allocate all usable points before confirming"); return false; }
        OpenPage(EParityPage::Play); return true;
    }
    if(Page==EParityPage::Atlas && AtlasCells.IsValidIndex(AtlasIndex)) {
        if(!Travel(TEXT("Atlas:")+AtlasCells[AtlasIndex])) return false;
        OpenPage(EParityPage::Play); return true;
    }
    if (Page==EParityPage::Save) {
        State()->SetPlayer(Scene->CurrentCellKey, FTransform(GetControlRotation(), GetActorLocation()));
        if (!State()->SaveSlot(SelectedSlot)) { Status=TEXT("Save failed"); return false; }
    } else if (Page==EParityPage::Load) {
        if (!State()->SlotExists(SelectedSlot)) { Status=TEXT("This slot is empty"); return false; }
        LoadConfirmChoice=0; Page=EParityPage::LoadConfirm; Status.Empty(); return true;
    } else if (Page==EParityPage::LoadConfirm) {
        if (LoadConfirmChoice != 0) { Page=EParityPage::Load; Status.Empty(); return true; }
        if (!LoadSlotAndApply(SelectedSlot)) {
            Page=EParityPage::Load; Status=TEXT("This slot has no playable save"); return false;
        }
    } else return false;
    LoadedSlot=SelectedSlot; OpenPage(EParityPage::Play); return true;
}
bool AParityPlayer::Aim(FParityTarget& Out) const
{
    if (!Scene || Page!=EParityPage::Play) return false;
    const FVector Eyes=Camera->GetComponentLocation();
    return Scene->TraceTarget(Eyes, Eyes+GetControlRotation().Vector()*250.f, Out);
}
bool AParityPlayer::Use()
{
    if (Page==EParityPage::Book) { CloseBook(); return true; }
    FParityTarget T; if(!Aim(T)) return false;
    if(T.Action==TEXT("Talk")) {
        FParityTrainingOffer Offer;
        FString Error;
        if(FParityTrainingData::LoadRohssanArmorerOffer(Offer,Error) &&
            FParityTrainingData::CanOpenRohssanOfferFromTalkTarget(Offer,Scene->CurrentCellKey,
                T.Action,T.RefKey,T.BaseKey,Error)) {
            ActiveTrainingRefKey=T.RefKey;
            ActiveTrainingCellKey=Scene->CurrentCellKey;
            ConversationSpeaker=Offer.TrainerName;
            OpenPage(EParityPage::Conversation);
            return true;
        }
        if (!Scene->ActivateSourcedTalk(T)) { Status=Error.IsEmpty()?TEXT("No sourced conversation is available"):Error; return false; }
        ConversationSpeaker=T.DisplayName;
        OpenPage(EParityPage::Conversation);
        return true;
    }
    if(T.Action==TEXT("ReadBook")) {
        if (T.BaseKey.IsEmpty() || T.BookSkillIndex<0 || T.BookSkillIndex>=21) return false;
        OpenBookBaseKey=T.BaseKey; OpenBookSourceEditorId=T.BookSourceEditorId; OpenBookSkillIndex=T.BookSkillIndex;
        OpenPage(EParityPage::Book); return true;
    }
    if(T.Action==TEXT("ProgressionSeed")) { State()->SeedObservedPendingLevelScenario(); Status=TEXT("Observed pending-level inspection state loaded"); return true; }
    if(T.Action==TEXT("RestBed")) {
        UParityState* RestState=State();
        // The archived TimeScale is 30 game seconds per real second: 120 seconds advances one game hour.
        if(!RestState || !RestState->AdvanceGameClock(120.f,30.f)) { Status=TEXT("Could not rest"); return false; }
        RestState->RefreshLevelUpPendingFromExperience();
        if(RestState->BeginRestLevelUp()) { OpenPage(EParityPage::LevelUp); return true; }
        Status=TEXT("Rested for one hour"); return true;
    }
    FTransform Arrival;
    if(!Scene->ActivateTarget(T, Arrival)) return false;
    if(T.Action==TEXT("Door")) {
        RestorePose(Arrival);
        LastDoorPose=FTransform(GetControlRotation(),GetActorLocation());
        LastDoorRef=T.RefKey;
        State()->SetPlayer(Scene->CurrentCellKey,LastDoorPose);
    }
    return true;
}
void AParityPlayer::CloseBook()
{
    const FString BaseKey=OpenBookBaseKey; const int32 SkillIndex=OpenBookSkillIndex;
    OpenBookBaseKey.Empty(); OpenBookSourceEditorId.Empty(); OpenBookSkillIndex=INDEX_NONE;
    OpenPage(EParityPage::Play); bool bAwarded=false;
    if (!State()->RecordSkillBookRead(BaseKey,SkillIndex,bAwarded)) { Status=TEXT("Could not record this reading"); return; }
    Status=bAwarded?TEXT("Skill increased"):TEXT("This book base was already read");
}

FString AParityPlayer::Prompt() const
{
    FParityTarget T; if(!Aim(T)) return FString();
    return T.PromptAction + TEXT("  ") + T.DisplayName;
}

static FString FormatContextualWeight(float Weight)
{
    FString Text=FString::Printf(TEXT("%.3f"),Weight);
    while (Text.Contains(TEXT(".")) && Text.EndsWith(TEXT("0"))) Text.LeftChopInline(1);
    if (Text.EndsWith(TEXT("."))) Text.LeftChopInline(1);
    return Text;
}

static TSharedPtr<const FCompositeFont> GContextualTitleComposite;
static TSharedPtr<const FCompositeFont> GContextualMediumComposite;

static bool IsFontPayloadResident(const FCompositeFont* Composite,const FName& Typeface)
{
    if (!Composite || Composite->DefaultTypeface.Fonts.Num()!=1 || Composite->DefaultTypeface.Fonts[0].Name!=Typeface)
        return false;
    const FFontFaceDataConstPtr Data=Composite->DefaultTypeface.Fonts[0].Font.GetFontFaceData();
    return Data.IsValid() && Data->HasData();
}

bool AParityHUD::EnsureContextualItemAssetsLoaded()
{
    if (bContextualAssetsAttempted) return bContextualAssetsLoaded;
    bContextualAssetsAttempted=true;
    const FString AssetDir=FPaths::ProjectContentDir()/TEXT("ParityData/HudAssets");
    auto ImportHudTexture=[&](const TCHAR* Name) -> UTexture2D* {
        TArray<uint8> Png;
        if (!FFileHelper::LoadFileToArray(Png,*(AssetDir/Name)) || Png.IsEmpty()) return nullptr;
        UTexture2D* Texture=FImageUtils::ImportBufferAsTexture2D(Png);
        if (Texture) {
            Texture->SRGB=true;
            Texture->AddressX=TA_Clamp;
            Texture->AddressY=TA_Clamp;
            Texture->Filter=TF_Bilinear;
            Texture->UpdateResource();
        }
        return Texture;
    };
    ContextualCardFrame=ImportHudTexture(TEXT("T_UI_SimpleFrame.png"));
    ContextualIconAtlas=ImportHudTexture(TEXT("T_All_Modern_Small_White_Icons.png"));
    ContextualKeyLeft=ImportHudTexture(TEXT("T_Input_Backgound_Left.png"));
    ContextualKeyMiddle=ImportHudTexture(TEXT("T_Input_Backgound_Middle.png"));
    ContextualKeyRight=ImportHudTexture(TEXT("T_Input_Backgound_Right.png"));
    TArray<uint8> TitleFontBytes,MediumFontBytes;
    const bool bTitleFontBytes=FFileHelper::LoadFileToArray(TitleFontBytes,*(AssetDir/TEXT("KingthingsPetrockPro.otf"))) && TitleFontBytes.Num()>0;
    const bool bMediumFontBytes=FFileHelper::LoadFileToArray(MediumFontBytes,*(AssetDir/TEXT("RobinsonMedium.otf"))) && MediumFontBytes.Num()>0;
    if (bTitleFontBytes) {
        ContextualTitleFontFace=NewObject<UFontFace>(this);
        ContextualTitleFontFace->SourceFilename=AssetDir/TEXT("KingthingsPetrockPro.otf");
        ContextualTitleFontFace->Hinting=EFontHinting::Default;
        ContextualTitleFontFace->LoadingPolicy=EFontLoadingPolicy::Inline;
        ContextualTitleFontFace->FontFaceData=FFontFaceData::MakeFontFaceData(MoveTemp(TitleFontBytes));
        TSharedRef<FCompositeFont> Composite=MakeShared<FCompositeFont>();
        FTypefaceEntry& Entry=Composite->DefaultTypeface.Fonts.Emplace_GetRef(FName(TEXT("Regular-Bold")));
        Entry.Font=FFontData(ContextualTitleFontFace);
        GContextualTitleComposite=Composite;
    }
    if (bMediumFontBytes) {
        ContextualMediumFontFace=NewObject<UFontFace>(this);
        ContextualMediumFontFace->SourceFilename=AssetDir/TEXT("RobinsonMedium.otf");
        ContextualMediumFontFace->Hinting=EFontHinting::Default;
        ContextualMediumFontFace->LoadingPolicy=EFontLoadingPolicy::Inline;
        ContextualMediumFontFace->FontFaceData=FFontFaceData::MakeFontFaceData(MoveTemp(MediumFontBytes));
        TSharedRef<FCompositeFont> Composite=MakeShared<FCompositeFont>();
        FTypefaceEntry& Entry=Composite->DefaultTypeface.Fonts.Emplace_GetRef(FName(TEXT("Medium")));
        Entry.Font=FFontData(ContextualMediumFontFace);
        GContextualMediumComposite=Composite;
    }
    if (GContextualTitleComposite.IsValid()) {
        ContextualTitleCanvasFont=NewObject<UFont>(this);
        ContextualTitleCanvasFont->FontCacheType=EFontCacheType::Runtime;
        ContextualTitleCanvasFont->RuntimeFontSource=ERuntimeFontSource::Asset;
        ContextualTitleCanvasFont->LegacyFontSize=16;
        ContextualTitleCanvasFont->LegacyFontName=FName(TEXT("Regular-Bold"));
        ContextualTitleCanvasFont->GetMutableInternalCompositeFont()=*GContextualTitleComposite;
    }
    if (GContextualMediumComposite.IsValid()) {
        ContextualMediumCanvasFont=NewObject<UFont>(this);
        ContextualMediumCanvasFont->FontCacheType=EFontCacheType::Runtime;
        ContextualMediumCanvasFont->RuntimeFontSource=ERuntimeFontSource::Asset;
        ContextualMediumCanvasFont->LegacyFontSize=16;
        ContextualMediumCanvasFont->LegacyFontName=FName(TEXT("Medium"));
        ContextualMediumCanvasFont->GetMutableInternalCompositeFont()=*GContextualMediumComposite;
    }
    const bool bTitleCanvasFontReady=ContextualTitleCanvasFont && ContextualTitleCanvasFont->FontCacheType==EFontCacheType::Runtime &&
        IsFontPayloadResident(ContextualTitleCanvasFont->GetCompositeFont(),FName(TEXT("Regular-Bold")));
    const bool bMediumCanvasFontReady=ContextualMediumCanvasFont && ContextualMediumCanvasFont->FontCacheType==EFontCacheType::Runtime &&
        IsFontPayloadResident(ContextualMediumCanvasFont->GetCompositeFont(),FName(TEXT("Medium")));
    bContextualAssetsLoaded=ContextualCardFrame && ContextualIconAtlas && ContextualKeyLeft && ContextualKeyMiddle && ContextualKeyRight &&
        ContextualCardFrame->GetSizeX()==128 && ContextualCardFrame->GetSizeY()==32 &&
        ContextualIconAtlas->GetSizeX()==512 && ContextualIconAtlas->GetSizeY()==32 &&
        ContextualKeyLeft->GetSizeX()==16 && ContextualKeyLeft->GetSizeY()==32 &&
        ContextualKeyMiddle->GetSizeX()==16 && ContextualKeyMiddle->GetSizeY()==32 &&
        ContextualKeyRight->GetSizeX()==16 && ContextualKeyRight->GetSizeY()==32 &&
        bTitleFontBytes && bMediumFontBytes && ContextualTitleFontFace && ContextualMediumFontFace &&
        ContextualTitleFontFace->FontFaceData->HasData() && ContextualMediumFontFace->FontFaceData->HasData() &&
        bTitleCanvasFontReady && bMediumCanvasFontReady;
    return bContextualAssetsLoaded;
}

bool AParityHUD::HasContextualFontPayloadsResident() const
{
    return ContextualTitleCanvasFont && ContextualTitleCanvasFont->FontCacheType==EFontCacheType::Runtime &&
        ContextualMediumCanvasFont && ContextualMediumCanvasFont->FontCacheType==EFontCacheType::Runtime &&
        IsFontPayloadResident(ContextualTitleCanvasFont->GetCompositeFont(),FName(TEXT("Regular-Bold"))) &&
        IsFontPayloadResident(ContextualMediumCanvasFont->GetCompositeFont(),FName(TEXT("Medium")));
}

FString AParityHUD::GetContextualAssetDiagnostics() const
{
    auto Texture=[&](const UTexture2D* T) {
        return T ? FString::Printf(TEXT("%dx%d/resource=%s"),T->GetSizeX(),T->GetSizeY(),T->GetResource()?TEXT("yes"):TEXT("no")) : FString(TEXT("missing"));
    };
    return FString::Printf(TEXT("frame=%s;atlas=%s;keyL=%s;keyM=%s;keyR=%s;titleFace=%s;mediumFace=%s;titleCache=%s;mediumCache=%s"),
        *Texture(ContextualCardFrame),*Texture(ContextualIconAtlas),*Texture(ContextualKeyLeft),*Texture(ContextualKeyMiddle),*Texture(ContextualKeyRight),
        ContextualTitleFontFace&&ContextualTitleFontFace->FontFaceData->HasData()?TEXT("resident"):TEXT("missing"),
        ContextualMediumFontFace&&ContextualMediumFontFace->FontFaceData->HasData()?TEXT("resident"):TEXT("missing"),
        ContextualTitleCanvasFont&&ContextualTitleCanvasFont->FontCacheType==EFontCacheType::Runtime?TEXT("runtime"):TEXT("missing"),
        ContextualMediumCanvasFont&&ContextualMediumCanvasFont->FontCacheType==EFontCacheType::Runtime?TEXT("runtime"):TEXT("missing"));
}

AParityGameMode::AParityGameMode() { DefaultPawnClass=AParityPlayer::StaticClass(); HUDClass=AParityHUD::StaticClass(); }
void AParityGameMode::RestartPlayer(AController* NewPlayer)
{
    if(!FindPlayerStart(NewPlayer)) GetWorld()->SpawnActor<APlayerStart>(FVector(0,0,500),FRotator::ZeroRotator);
    Super::RestartPlayer(NewPlayer);
    if(AParityPlayer* P=Cast<AParityPlayer>(NewPlayer->GetPawn())) P->InitializeSession();
}
void AParityGameMode::StartPlay()
{
    Super::StartPlay();
    if (ADirectionalLight* Sun=GetWorld()->SpawnActor<ADirectionalLight>(FVector(0,0,700), FRotator(-65,25,0))) {
        Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
        Sun->GetLightComponent()->SetIntensity(3.0f);
    }
}
void AParityHUD::DrawHUD()
{
    Super::DrawHUD();
    AParityPlayer* P=Cast<AParityPlayer>(GetOwningPawn());
    if(!Canvas || !P || !P->Scene) return;
    float Y=45.f;
    auto Line=[&](const FString& Text) { DrawText(Text,FLinearColor::White,40,Y,GEngine->GetMediumFont(),1.1f); Y+=28.f; };
    if(P->Page==EParityPage::Play) {
        DrawText(TEXT("+"),FLinearColor::White,Canvas->SizeX*0.5f-4,Canvas->SizeY*0.5f-8);
        FParityTarget ItemTarget;
        if (P->Aim(ItemTarget) && ItemTarget.Action==TEXT("Take") && ItemTarget.bHasItemMetadata)
        {
            const bool bAssetsReady=EnsureContextualItemAssetsLoaded();
            // Retail's centered item card occupies about 120x48 pixels at 1280x540.
            // Keep the layout proportional while avoiding a full-screen-scale prompt.
            const float HudScale=Canvas->SizeY/540.f;
            const float CardWidth=120.f*HudScale, CardHeight=48.f*HudScale;
            const float CardX=(Canvas->SizeX-CardWidth)*.5f, CardY=Canvas->SizeY*.5926f;
            const float CenterX=Canvas->SizeX*.5f;
            DrawRect(FLinearColor(0.006f,0.005f,0.007f,.91f),CardX,CardY,CardWidth,CardHeight);
            if (bAssetsReady && ContextualCardFrame->GetResource()) {
                FCanvasTileItem Frame(FVector2D(CardX,CardY),ContextualCardFrame->GetResource(),FVector2D(CardWidth,CardHeight),FLinearColor(.40f,.065f,.06f,1.f));
                Frame.BlendMode=SE_BLEND_Translucent;
                Canvas->DrawItem(Frame);
            } else {
                DrawRect(FLinearColor(.20f,.008f,.03f,.72f),CardX,CardY,CardWidth,CardHeight);
                DrawRect(FLinearColor(.006f,.005f,.007f,.91f),CardX+HudScale,CardY+HudScale,CardWidth-2.f*HudScale,CardHeight-2.f*HudScale);
            }
            const FLinearColor Accent=ItemTarget.PromptAction==TEXT("Steal")?FLinearColor(0.73f,0.022f,0.053f,1.f):FLinearColor::White;
            UFont* TitleCanvasFont=bAssetsReady?ContextualTitleCanvasFont.Get():nullptr;
            if (!TitleCanvasFont) TitleCanvasFont=GEngine->GetMediumFont();
            Canvas->K2_DrawText(TitleCanvasFont,ItemTarget.DisplayName,FVector2D(CenterX,CardY+9.f*HudScale),FVector2D(.76f*HudScale,.76f*HudScale),Accent,0.f,FLinearColor::Black,FVector2D(0,0),true,false,false,FLinearColor::Black);
            const float IconSize=12.f*HudScale, StatsY=CardY+27.f*HudScale;
            const float StatsLeft=CenterX-27.f*HudScale;
            auto DrawStatGlyph=[&](int32 Column,float X) {
                if (!ContextualIconAtlas || !ContextualIconAtlas->GetResource()) return;
                const float U0=static_cast<float>(Column)/16.f, U1=static_cast<float>(Column+1)/16.f;
                FCanvasTileItem Glyph(FVector2D(X,StatsY),ContextualIconAtlas->GetResource(),FVector2D(IconSize,IconSize),
                    FVector2D(U0,0.f),FVector2D(U1,1.f),FLinearColor::White);
                Glyph.BlendMode=SE_BLEND_Translucent; Canvas->DrawItem(Glyph);
            };
            UFont* DetailCanvasFont=bAssetsReady?ContextualMediumCanvasFont.Get():nullptr;
            if (!DetailCanvasFont) DetailCanvasFont=GEngine->GetMediumFont();
            if (ContextualIconAtlas && ContextualIconAtlas->GetResource()) {
                DrawStatGlyph(1,StatsLeft);
                DrawStatGlyph(7,CenterX+9.f*HudScale);
                Canvas->K2_DrawText(DetailCanvasFont,FormatContextualWeight(ItemTarget.Weight),FVector2D(StatsLeft+15.f*HudScale,StatsY-1.f*HudScale),FVector2D(.62f*HudScale,.62f*HudScale),FLinearColor::White,0.f,FLinearColor::Black,FVector2D(0,0),false,false,false,FLinearColor::Black);
                Canvas->K2_DrawText(DetailCanvasFont,FString::FromInt(ItemTarget.Value),FVector2D(CenterX+24.f*HudScale,StatsY-1.f*HudScale),FVector2D(.62f*HudScale,.62f*HudScale),FLinearColor::White,0.f,FLinearColor::Black,FVector2D(0,0),false,false,false,FLinearColor::Black);
            } else {
                const FString Stats=FString::Printf(TEXT("Wt %s  Val %d"),*FormatContextualWeight(ItemTarget.Weight),ItemTarget.Value);
                Canvas->K2_DrawText(GEngine->GetMediumFont(),Stats,FVector2D(CenterX,StatsY),FVector2D(.72f*HudScale,.72f*HudScale),FLinearColor::White,0.f,FLinearColor::Black,FVector2D(0,0),true,false,false,FLinearColor::Black);
            }
            const float KeyWidth=16.f*HudScale, KeyHeight=16.f*HudScale;
            const float ActionY=CardY+CardHeight+12.f*HudScale;
            const float KeyX=CenterX-25.f*HudScale, KeyCap=5.f*HudScale, KeyMiddle=6.f*HudScale;
            if (ContextualKeyLeft && ContextualKeyMiddle && ContextualKeyRight && ContextualKeyLeft->GetResource() && ContextualKeyMiddle->GetResource() && ContextualKeyRight->GetResource()) {
                FCanvasTileItem Left(FVector2D(KeyX,ActionY),ContextualKeyLeft->GetResource(),FVector2D(KeyCap,KeyHeight),FLinearColor::White);
                FCanvasTileItem Middle(FVector2D(KeyX+KeyCap,ActionY),ContextualKeyMiddle->GetResource(),FVector2D(KeyMiddle,KeyHeight),FLinearColor::White);
                FCanvasTileItem Right(FVector2D(KeyX+KeyCap+KeyMiddle,ActionY),ContextualKeyRight->GetResource(),FVector2D(KeyCap,KeyHeight),FLinearColor::White);
                Left.BlendMode=SE_BLEND_Translucent; Middle.BlendMode=SE_BLEND_Translucent; Right.BlendMode=SE_BLEND_Translucent;
                Canvas->DrawItem(Left); Canvas->DrawItem(Middle); Canvas->DrawItem(Right);
            } else {
                DrawRect(FLinearColor(.56f,.54f,.50f,.92f),KeyX,ActionY,KeyWidth,KeyHeight);
                DrawRect(FLinearColor(.025f,.024f,.022f,.94f),KeyX+HudScale,ActionY+HudScale,KeyWidth-2.f*HudScale,KeyHeight-2.f*HudScale);
            }
            UFont* ActionCanvasFont=bAssetsReady?ContextualMediumCanvasFont.Get():nullptr;
            if (!ActionCanvasFont) ActionCanvasFont=GEngine->GetMediumFont();
            Canvas->K2_DrawText(ActionCanvasFont,TEXT("E"),FVector2D(KeyX+KeyWidth*.5f,ActionY+1.f*HudScale),FVector2D(.45f*HudScale,.45f*HudScale),FLinearColor::White,0.f,FLinearColor::Black,FVector2D(0,0),true,false,false,FLinearColor::Black);
            Canvas->K2_DrawText(ActionCanvasFont,ItemTarget.PromptAction,FVector2D(CenterX+12.f*HudScale,ActionY-1.f*HudScale),FVector2D(.66f*HudScale,.66f*HudScale),FLinearColor::White,0.f,FLinearColor::Black,FVector2D(0,0),true,false,false,FLinearColor::Black);
        }
        else DrawText(P->Prompt(),FLinearColor::White,Canvas->SizeX*.42f,Canvas->SizeY*.62f);
        DrawText(TEXT("WASD move    E interact    J journal    Tab menu"),FLinearColor::White,20,Canvas->SizeY-40);
        if(P->State()->GetSnapshot().bLevelUpPending) DrawText(TEXT("Level-up pending: rest in a bed"),FLinearColor::White,20,60);
        if(!P->Status.IsEmpty()) DrawText(P->Status,FLinearColor::White,20,90);
        return;
    }
    DrawRect(FLinearColor(0.025f,0.03f,0.04f,.95f),20,20,Canvas->SizeX-40,Canvas->SizeY-40);
    const FParitySnapshot& S=P->State()->GetSnapshot();
    if(P->Page==EParityPage::Book) {
        Line(TEXT("Book"));
        Line(TEXT("Text unavailable in this reconstruction's source records."));
        Line(TEXT("E or Esc closes the book"));
    } else if(P->Page==EParityPage::LevelUp) {
        Line(FString::Printf(TEXT("Level up  -  %d points remaining"), P->State()->LevelUpPointsRemaining()));
        Line(TEXT("1-8 select attribute    = add    - remove    Enter confirm    Esc cancel"));
        for(int32 I=0; I<8; ++I) { const FString Name(LevelNames[I]);
            Line(FString::Printf(TEXT("%s%d  %s   %d + %d%s"),P->SelectedAttribute==I?TEXT("> "):TEXT("  "),I+1,*Name,S.Attributes.FindRef(Name),S.LevelUpAllocations.FindRef(Name),I==7?TEXT("  (cost 4, max +1)"):TEXT("  (cost 1, max +5)")));
        }
    } else if(P->Page==EParityPage::Menu) {
        Line(TEXT("Oblivion Parity")); Line(FString::Printf(TEXT("Cell %s    Level %d"),*P->Scene->CurrentCellKey,S.Level));
        Line(TEXT("1  Save     2  Load     3  Journal & inventory     4  Travel     5  Skills"));
    } else if(P->Page==EParityPage::Title) {
        Line(TEXT("The Elder Scrolls IV: Oblivion Remastered"));
        const TCHAR* Options[]={TEXT("Continue"),TEXT("New"),TEXT("Load")};
        for(int32 I=0; I<UE_ARRAY_COUNT(Options); ++I)
            Line(FString::Printf(TEXT("%s %s"),P->TitleOption==I?TEXT(">"):TEXT(" "),Options[I]));
        Line(TEXT("Up / Down or 1-3 select    Enter confirm"));
    } else if(P->Page==EParityPage::TitleLoad || P->Page==EParityPage::Save || P->Page==EParityPage::Load) {
        const bool bTitleLoad=P->Page==EParityPage::TitleLoad;
        Line(bTitleLoad?TEXT("Load Game"):(P->Page==EParityPage::Save?TEXT("Save game"):TEXT("Load game")));
        for(int I=1; I<=2; ++I) Line(FString::Printf(TEXT("%s  %d    %s"),P->SelectedSlot==I?TEXT(">"):TEXT(" "),I,*P->State()->SlotPreviewText(I)));
        Line(bTitleLoad?TEXT("1 / 2 or Up / Down select    Enter Load Save    Esc Back"):TEXT("1 / 2 select    Enter confirm"));
    } else if(P->Page==EParityPage::TitleLoadConfirm) {
        Line(P->LoadConfirmationText());
        Line(P->TitleLoadConfirmChoice==0?TEXT("> Yes     No"):TEXT("  Yes   > No"));
        Line(TEXT("1 / 2 or Left / Right select    Enter confirm    Esc back to slots"));
    } else if(P->Page==EParityPage::LoadConfirm) {
        Line(P->LoadConfirmationText());
        Line(FString::Printf(TEXT("Slot %d"),P->SelectedSlot));
        Line(P->LoadConfirmChoice==0?TEXT("> Yes     No"):TEXT("  Yes   > No"));
        Line(TEXT("1 / 2 or Left / Right select    Enter confirm    Esc back"));
    } else if(P->Page==EParityPage::Journal) {
        Line(TEXT("Journal & inventory"));
        for(const FString& Entry:S.SE38Journal) Line(Entry);
        for(const FParityItem& Item:S.Inventory) Line(Item.DisplayName);
        if(S.Inventory.IsEmpty() && S.SE38Journal.IsEmpty()) Line(TEXT("No entries yet"));
    } else if(P->Page==EParityPage::Skills) {
        Line(TEXT("Character skills"));
        Line(TEXT("Read-only ranks    Esc / Tab returns to menu"));
        for(int32 Row=0; Row<11; ++Row) {
            auto SkillText=[&](int32 Index) {
                if(!S.Skills.IsValidIndex(Index)) return FString(TEXT("[missing skill]"));
                const FParitySkill& Skill=S.Skills[Index];
                const FString Label=UParityState::SkillDisplayName(Skill.SkillKey);
                return Label.IsEmpty()?FString(TEXT("[invalid skill]")):FString::Printf(TEXT("%-14s %3d"),*Label,Skill.Rank);
            };
            DrawText(SkillText(Row),FLinearColor::White,40,Y,GEngine->GetMediumFont(),1.1f);
            if(Row+11<S.Skills.Num()) DrawText(SkillText(Row+11),FLinearColor::White,430,Y,GEngine->GetMediumFont(),1.1f);
            Y+=28.f;
        }
    } else if(P->Page==EParityPage::Conversation) {
        if (P->ConversationSpeaker == TEXT("Una Armina")) {
            Line(TEXT("Una Armina"));
            Line(TEXT("Greeting recorded"));
            Line(TEXT("Esc Back"));
        } else if (P->ConversationSpeaker == TEXT("Ulfgar Fog-Eye")) {
            Line(TEXT("Ulfgar Fog-Eye"));
            Line(TEXT("Talk"));
            Line(TEXT("Esc Back"));
        } else {
            Line(TEXT("Rohssan"));
            Line(TEXT("1 Train"));
            Line(TEXT("Esc Back"));
        }
    } else if(P->Page==EParityPage::Training) {
        FParityTrainingOffer Offer;
        FString Error;
        if (!FParityTrainingData::LoadRohssanArmorerOffer(Offer,Error)) {
            Line(TEXT("Training unavailable"));
            Line(Error);
        } else {
            const FParityTrainingEvaluation Evaluation=P->State()->EvaluateTrainingOffer(Offer);
            Line(TEXT("Training offers"));
            Line(FString::Printf(TEXT("%s - %s"),*Offer.TrainerName,*Offer.MenuLocation));
            Line(FString::Printf(TEXT("Armorer %d / %d    Lessons %d / %d    Gold %d"),Evaluation.SkillRank,Evaluation.SkillCap,Evaluation.LessonsUsed,Evaluation.LessonsLimit,Evaluation.Gold));
            if (Evaluation.bOfferVisible && Evaluation.bQuoteKnown)
                Line(FString::Printf(TEXT("Observed quote: %d gold"),Evaluation.Cost));
            else Line(TEXT("No observed quote for this skill rank"));
            Line(Evaluation.bTrainEnabled?FString(TEXT("Enter Train to purchase")):FString::Printf(TEXT("Train unavailable: %s"),*Evaluation.Reason));
            Line(TEXT("Esc Back"));
        }
    } else if(P->Page==EParityPage::Atlas) {
        Line(TEXT("Portal atlas")); Line(TEXT("1 / 2 previous or next    3 / 4 skip 20    Enter travel"));
        for(int I=FMath::Max(P->AtlasIndex-2,0);I<FMath::Min(P->AtlasIndex+4,P->AtlasCells.Num());++I) {
            const FString& Key=P->AtlasCells[I];
            const auto Links=FParityAtlas::InCell(Key);
            Line(FString::Printf(TEXT("%s %s    %s"),I==P->AtlasIndex?TEXT(">"):TEXT(" "),*Key,Links.IsEmpty()?TEXT(""):*Links[0].CellName));
        }
    } else { Line(TEXT("Travel")); Line(TEXT("1  Adrian's house    2  Elven Gardens    3  Count's Arms    4  Battlehorn basement")); Line(TEXT("5  Museum quest inspection    6  Portal atlas (starts at Market District)")); Line(TEXT("7  Anvil lighthouse    8  Bruma guild    9  Tamriel landscape")); Line(TEXT("0  Imperial City Waterfront — Bloated Float")); }
    Line(P->Status); Line(TEXT("Esc back"));
}
