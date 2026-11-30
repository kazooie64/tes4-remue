#pragma once
#include "CoreMinimal.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Dom/JsonValue.h"
#include "ParityMovement.generated.h"

// Paired-player grounded movement and bounded collision telemetry.
UCLASS()
class OBLIVIONPARITY_API UParityMovement : public UCharacterMovementComponent
{
    GENERATED_BODY()
public:
    UParityMovement();
    virtual float GetMaxAcceleration() const override;
    virtual float GetMaxBrakingDeceleration() const override;
    void UseGroundGait(bool bWalking, float HelperSpeed);
    void ConfigureArmedRunner(float SpeedAttribute, float Athletics, float EquippedWeight);
    void BeginCollisionCapture(int32 Limit=8192);
    void EndCollisionCapture() { bCapture=false; }
    int32 GetDroppedCollisionEvents() const { return Dropped; }
    TArray<TSharedPtr<FJsonValue>> DrainCollisionEvents();
    virtual void TickComponent(float DeltaTime,ELevelTick TickType,FActorComponentTickFunction* ThisTickFunction) override;
    virtual void HandleImpact(const FHitResult& Hit,float TimeSlice=0.f,const FVector& MoveDelta=FVector::ZeroVector) override;
    virtual float SlideAlongSurface(const FVector& Delta,float Time,const FVector& Normal,FHitResult& Hit,bool bHandleImpact) override;
    virtual bool StepUp(const FVector& GravDir,const FVector& Delta,const FHitResult& Hit,FStepDownResult* OutStepDownResult=nullptr) override;
    void AdvanceMovementForScenario(float DeltaSeconds)
    {
        FActorComponentTickFunction* TickFunction = &PrimaryComponentTick;
        TickComponent(DeltaSeconds, LEVELTICK_All, TickFunction);
    }
    void SetPairedPawnSlideGuardForDiagnostic(bool bEnabled) { bPairedPawnSlideGuard=bEnabled; }
    bool GetPairedPawnSlideGuardForDiagnostic() const { return bPairedPawnSlideGuard; }
private:
    float GroundWalkCap=0.f;
    bool bGroundWalkGait=false;
    bool bCapture=false;
    // Matches the constructor-initialized native byte at +0x1174. Its game meaning is unknown.
    bool bPairedPawnSlideGuard=true;
    int32 Maximum=8192, Dropped=0;
    TArray<TSharedPtr<FJsonValue>> Events;
    TSharedRef<FJsonObject> Snapshot(const TCHAR* Kind) const;
    void Push(const TSharedRef<FJsonObject>& Event);
    void RecordSlideDispatch(const FVector& InputDelta,const FVector& ForwardedDelta,float Time,
        const FVector& Normal,const FHitResult& Hit,bool bPawnHit,bool bBaseCalled,
        bool bHandleImpact,float Result,const FVector& Start,const FVector& End);
};
