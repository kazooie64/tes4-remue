#include "ParityPlacedActor.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

AParityPlacedActor::AParityPlacedActor()
{
    PrimaryActorTick.bCanEverTick = false;
    ActorRoot = CreateDefaultSubobject<USceneComponent>(TEXT("ActorRoot"));
    SetRootComponent(ActorRoot);

    DiagnosticProxy = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("DiagnosticProxy"));
    DiagnosticProxy->SetupAttachment(ActorRoot);
    DiagnosticProxy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    DiagnosticProxy->ComponentTags.Add(TEXT("DiagnosticOnly"));
    if (UStaticMesh* Capsule = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Capsule.Capsule")))
        DiagnosticProxy->SetStaticMesh(Capsule);
    DiagnosticProxy->SetRelativeScale3D(FVector(0.45f, 0.45f, 0.90f));

    DiagnosticLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("DiagnosticLabel"));
    DiagnosticLabel->SetupAttachment(ActorRoot);
    DiagnosticLabel->SetRelativeLocation(FVector(0, 0, 125));
    DiagnosticLabel->SetHorizontalAlignment(EHTA_Center);
    DiagnosticLabel->SetVerticalAlignment(EVRTA_TextCenter);
    DiagnosticLabel->SetTextRenderColor(FColor(255, 215, 0));
    DiagnosticLabel->SetWorldSize(30.f);
    DiagnosticLabel->ComponentTags.Add(TEXT("DiagnosticOnly"));
    DiagnosticLabel->SetHiddenInGame(true);
}

void AParityPlacedActor::ConfigureSourcedIdentity(const FString& InRefKey, const FString& InBaseKey,
                                                   const FString& InCellKey, const FTransform& InSourceTransform, float InitialHealth)
{
    // Fresh sourced actors use the measured named-actor baseline; saved records override it below.
    RefKey = InRefKey;
    BaseKey = InBaseKey;
    SourceCellKey = InCellKey;
    IdentityKind = TEXT("sourced placed reference; diagnostic visual proxy");
    bPersistenceBound = true;
    InitialSourceTransform = InSourceTransform;
    PersistedHealth = InitialHealth;
    bDiagnosticDead = false;
    SetActorTransform(InSourceTransform, false, nullptr, ETeleportType::TeleportPhysics);
    FString Scenario;
    const bool bScenarioInspection = FParse::Value(FCommandLine::Get(), TEXT("ParityScenario="), Scenario) && !Scenario.IsEmpty();
    DiagnosticLabel->SetHiddenInGame(!bScenarioInspection);
    RefreshDiagnosticLabel();
}

void AParityPlacedActor::ConfigureDiagnosticControl(const FString& InRefKey, const FString& InBaseKey,
                                                     const FString& InCellKey, const FTransform& InTransform,
                                                     float InHealth, bool bInDead)
{
    RefKey = InRefKey;
    BaseKey = InBaseKey;
    SourceCellKey = InCellKey;
    IdentityKind = TEXT("synthetic same-base isolation control; diagnostic only");
    bPersistenceBound = false;
    InitialSourceTransform = InTransform;
    PersistedHealth = InHealth;
    bDiagnosticDead = bInDead;
    SetActorTransform(InTransform, false, nullptr, ETeleportType::TeleportPhysics);
    FString Scenario;
    const bool bScenarioInspection = FParse::Value(FCommandLine::Get(), TEXT("ParityScenario="), Scenario) && !Scenario.IsEmpty();
    DiagnosticLabel->SetHiddenInGame(!bScenarioInspection);
    RefreshDiagnosticLabel();
}

bool AParityPlacedActor::ApplyPersistenceRecord(const FParityNPC& Record)
{
    if (!bPersistenceBound || Record.RefKey != RefKey || !UParityState::IsValidPlacedNPCRecord(Record)) return false;
    PersistedHealth = Record.Health;
    bDiagnosticDead = Record.bDead;
    SetActorTransform(Record.Transform, false, nullptr, ETeleportType::TeleportPhysics);
    RefreshDiagnosticLabel();
    return true;
}

FParityNPC AParityPlacedActor::CapturePersistenceRecord() const
{
    FParityNPC Record;
    Record.RefKey = RefKey;
    Record.BaseKey = BaseKey;
    Record.Cell = SourceCellKey;
    Record.Transform = bUseScenarioCaptureTransformOverride ? ScenarioCaptureTransformOverride : GetActorTransform();
    Record.Health = PersistedHealth;
    Record.bDead = bDiagnosticDead;
    return Record;
}

void AParityPlacedActor::SetPersistenceTransformOverrideForScenario(const FTransform& InTransform, bool bEnable)
{
    FString Scenario;
    if (!FParse::Value(FCommandLine::Get(), TEXT("ParityScenario="), Scenario) || Scenario != TEXT("actor-capture-retry")) return;
    bUseScenarioCaptureTransformOverride = bEnable;
    if (bEnable) ScenarioCaptureTransformOverride = InTransform;
}

void AParityPlacedActor::ApplyDiagnosticState(float InHealth, bool bInDead, const FTransform& InTransform)
{
    if (!FMath::IsFinite(InHealth) || !InTransform.IsValid()) return;
    PersistedHealth = InHealth;
    bDiagnosticDead = bInDead;
    SetActorTransform(InTransform, false, nullptr, ETeleportType::TeleportPhysics);
    RefreshDiagnosticLabel();
}

bool AParityPlacedActor::MatchesDiagnosticState(float ExpectedHealth, bool bExpectedDead,
                                                 const FTransform& ExpectedTransform, float Tolerance) const
{
    const FVector ActualLocation = GetActorLocation();
    const FVector ExpectedLocation = ExpectedTransform.GetLocation();
    const FRotator ActualRotation = GetActorRotation();
    const FRotator ExpectedRotation = ExpectedTransform.Rotator();
    return FMath::IsNearlyEqual(PersistedHealth, ExpectedHealth, KINDA_SMALL_NUMBER) &&
        bDiagnosticDead == bExpectedDead &&
        ActualLocation.Equals(ExpectedLocation, Tolerance) &&
        ActualRotation.Equals(ExpectedRotation, Tolerance);
}

void AParityPlacedActor::RefreshDiagnosticLabel()
{
    if (!DiagnosticLabel) return;
    const FString Form = RefKey.IsEmpty() ? TEXT("unbound") : RefKey;
    const FString Name = RefKey == TEXT("Oblivion.esm:00BC82")
        ? TEXT("Ulfgar Fog-Eye") : TEXT("Diagnostic actor");
    DiagnosticLabel->SetText(FText::FromString(Name + TEXT("\n") + Form + TEXT("\nDIAGNOSTIC PROXY")));
}
