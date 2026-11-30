#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ParityState.h"
#include "ParityPlacedActor.generated.h"

UCLASS()
class OBLIVIONPARITY_API AParityPlacedActor : public AActor
{
    GENERATED_BODY()
public:
    AParityPlacedActor();

    UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> ActorRoot;
    UPROPERTY(VisibleAnywhere) TObjectPtr<class UStaticMeshComponent> DiagnosticProxy;
    UPROPERTY(VisibleAnywhere) TObjectPtr<class UTextRenderComponent> DiagnosticLabel;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) FString RefKey;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) FString BaseKey;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) FString SourceCellKey;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) FString IdentityKind;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) float PersistedHealth = 100.f;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) bool bDiagnosticDead = false;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) bool bPersistenceBound = false;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) FTransform InitialSourceTransform = FTransform::Identity;

    void ConfigureSourcedIdentity(const FString& InRefKey, const FString& InBaseKey,
                                  const FString& InCellKey, const FTransform& InSourceTransform, float InitialHealth);
    void ConfigureDiagnosticControl(const FString& InRefKey, const FString& InBaseKey,
                                    const FString& InCellKey, const FTransform& InTransform,
                                    float InHealth, bool bInDead);
    bool ApplyPersistenceRecord(const FParityNPC& Record);
    FParityNPC CapturePersistenceRecord() const;
    void ApplyDiagnosticState(float InHealth, bool bInDead, const FTransform& InTransform);
    void SetPersistenceTransformOverrideForScenario(const FTransform& InTransform, bool bEnable);
    bool MatchesDiagnosticState(float ExpectedHealth, bool bExpectedDead,
                                const FTransform& ExpectedTransform, float Tolerance) const;

private:
    FTransform ScenarioCaptureTransformOverride = FTransform::Identity;
    bool bUseScenarioCaptureTransformOverride = false;
    void RefreshDiagnosticLabel();
};
