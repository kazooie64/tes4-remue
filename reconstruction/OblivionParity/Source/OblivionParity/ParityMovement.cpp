#include "ParityMovement.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Dom/JsonObject.h"

namespace
{
TArray<TSharedPtr<FJsonValue>> Vec(const FVector& V)
{
    return {MakeShared<FJsonValueNumber>(V.X),MakeShared<FJsonValueNumber>(V.Y),MakeShared<FJsonValueNumber>(V.Z)};
}
TSharedRef<FJsonObject> HitRecord(const FHitResult& Hit)
{
    auto O=MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("blocking"),Hit.bBlockingHit); O->SetBoolField(TEXT("initial_overlap"),Hit.bStartPenetrating);
    O->SetNumberField(TEXT("fraction"),Hit.Time); O->SetNumberField(TEXT("distance_cm"),Hit.Distance);
    O->SetNumberField(TEXT("penetration_depth_cm"),Hit.PenetrationDepth);
    O->SetArrayField(TEXT("location"),Vec(Hit.Location)); O->SetArrayField(TEXT("impact_point"),Vec(Hit.ImpactPoint));
    O->SetArrayField(TEXT("normal"),Vec(Hit.Normal)); O->SetArrayField(TEXT("impact_normal"),Vec(Hit.ImpactNormal));
    O->SetStringField(TEXT("actor"),Hit.GetActor()?Hit.GetActor()->GetName():TEXT(""));
    const UPrimitiveComponent* Component=Hit.GetComponent(); O->SetStringField(TEXT("component"),Component?Component->GetName():TEXT(""));
    TArray<TSharedPtr<FJsonValue>> Tags;
    if (Component) for (const FName& Tag:Component->ComponentTags) Tags.Add(MakeShared<FJsonValueString>(Tag.ToString()));
    O->SetArrayField(TEXT("component_tags"),Tags); return O;
}
}
UParityMovement::UParityMovement()
{
    MaxStepHeight=44.29999923706055f;
    SetWalkableFloorAngle(47.f);
}
void UParityMovement::UseGroundGait(bool bWalking,float HelperSpeed)
{
    bGroundWalkGait=bWalking;
    MaxWalkSpeed=HelperSpeed;
}
void UParityMovement::ConfigureArmedRunner(float SpeedAttribute,float Athletics,float EquippedWeight)
{
    // Shipped standing, drawn-weapon branch for the copied Adrian character.
    // The effective run multiplier (3.5) also appears in the cooked player export.
    const float Load=FMath::Clamp(EquippedWeight,0.f,150.f)/150.f;
    const float BaseSpeed=(1.f-Load*.4f)*(90.f+40.f*(SpeedAttribute*.01f));
    GroundWalkCap=BaseSpeed*1.42875f;
    const float RunScale=3.5f+(Athletics*.75f)*.01f;
    UseGroundGait(false,(BaseSpeed*RunScale)*1.42875f);
    // The paired pawn enables this on its movement subobject at 0x1448498b3.
    bUseSeparateBrakingFriction=true;
}
float UParityMovement::GetMaxAcceleration() const
{
    if (!IsMovingOnGround()) return Super::GetMaxAcceleration();
    // Paired walking getter 0x1447fc9f0. The reconstruction's current gait
    // supplies the helper. Both run and sprint have the same cooked duration.
    return GetMaxSpeed()/(bGroundWalkGait ? .1f : .2f);
}
float UParityMovement::GetMaxBrakingDeceleration() const
{
    if (!IsMovingOnGround()) return Super::GetMaxBrakingDeceleration();
    // 0x1447fcba0 includes the current speed only on its ordinary walk branch.
    if (bGroundWalkGait) return float(FMath::Max(double(GetMaxSpeed()),Velocity.Size())/double(.2f));
    return GetMaxSpeed()/.35f;
}
void UParityMovement::BeginCollisionCapture(int32 Limit)
{
    Events.Reset(); Dropped=0; Maximum=FMath::Clamp(Limit,1,65536); bCapture=true;
}
TArray<TSharedPtr<FJsonValue>> UParityMovement::DrainCollisionEvents()
{
    TArray<TSharedPtr<FJsonValue>> Result=MoveTemp(Events); Events.Reset(); return Result;
}
TSharedRef<FJsonObject> UParityMovement::Snapshot(const TCHAR* Kind) const
{
    auto O=MakeShared<FJsonObject>(); O->SetStringField(TEXT("kind"),Kind);
    O->SetNumberField(TEXT("frame"),double(GFrameCounter)); O->SetNumberField(TEXT("world_time"),GetWorld()?GetWorld()->GetTimeSeconds():0.);
    O->SetNumberField(TEXT("movement_mode"),int32(MovementMode));
    if(IsMovingOnGround() && GroundWalkCap>0.f) {
        // With Run reachable, the paired getter classifies achieved planar speed.
        O->SetStringField(TEXT("current_ground_gait"),!bGroundWalkGait && Velocity.SizeSquared2D()>FMath::Square(GroundWalkCap) ? TEXT("Run") : TEXT("Walk"));
        O->SetNumberField(TEXT("ground_walk_cap_cm_s"),GroundWalkCap);
    }
    O->SetArrayField(TEXT("location"),Vec(UpdatedComponent?UpdatedComponent->GetComponentLocation():FVector::ZeroVector));
    O->SetArrayField(TEXT("velocity"),Vec(Velocity)); O->SetArrayField(TEXT("acceleration"),Vec(Acceleration));
    O->SetArrayField(TEXT("last_input"),Vec(GetLastInputVector()));
    auto Floor=MakeShared<FJsonObject>(); Floor->SetBoolField(TEXT("blocking"),CurrentFloor.bBlockingHit);
    Floor->SetBoolField(TEXT("walkable"),CurrentFloor.IsWalkableFloor()); Floor->SetBoolField(TEXT("line_trace"),CurrentFloor.bLineTrace);
    Floor->SetNumberField(TEXT("distance_cm"),CurrentFloor.FloorDist); Floor->SetNumberField(TEXT("line_distance_cm"),CurrentFloor.LineDist);
    Floor->SetObjectField(TEXT("hit"),HitRecord(CurrentFloor.HitResult)); O->SetObjectField(TEXT("floor"),Floor);
    return O;
}
void UParityMovement::Push(const TSharedRef<FJsonObject>& Event)
{
    if (!bCapture) return;
    if (Events.Num()>=Maximum) { ++Dropped; return; }
    Events.Add(MakeShared<FJsonValueObject>(Event));
}
void UParityMovement::TickComponent(float DeltaTime,ELevelTick TickType,FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime,TickType,ThisTickFunction);
    if (bCapture) { auto O=Snapshot(TEXT("tick")); O->SetNumberField(TEXT("delta_seconds"),DeltaTime); Push(O); }
}
void UParityMovement::HandleImpact(const FHitResult& Hit,float TimeSlice,const FVector& MoveDelta)
{
    if (bCapture && Hit.bBlockingHit)
    {
        auto O=Snapshot(TEXT("impact")); O->SetNumberField(TEXT("time_slice"),TimeSlice);
        O->SetArrayField(TEXT("move_delta"),Vec(MoveDelta)); O->SetObjectField(TEXT("hit"),HitRecord(Hit)); Push(O);
    }
    Super::HandleImpact(Hit,TimeSlice,MoveDelta);
}
void UParityMovement::RecordSlideDispatch(const FVector& InputDelta,const FVector& ForwardedDelta,float Time,
    const FVector& Normal,const FHitResult& Hit,bool bPawnHit,bool bBaseCalled,
    bool bHandleImpact,float Result,const FVector& Start,const FVector& End)
{
    if (!bCapture) return;
    auto O=Snapshot(TEXT("slide"));
    O->SetArrayField(TEXT("input_delta"),Vec(InputDelta));
    O->SetArrayField(TEXT("forwarded_delta"),Vec(ForwardedDelta));
    O->SetArrayField(TEXT("normal"),Vec(Normal));
    O->SetNumberField(TEXT("time"),Time);
    O->SetBoolField(TEXT("pawn_hit"),bPawnHit);
    O->SetBoolField(TEXT("stock_guard"),bPairedPawnSlideGuard);
    O->SetBoolField(TEXT("base_called"),bBaseCalled);
    O->SetBoolField(TEXT("handle_impact"),bHandleImpact);
    O->SetNumberField(TEXT("slide_fraction"),Result);
    O->SetArrayField(TEXT("start_location"),Vec(Start));
    O->SetArrayField(TEXT("end_location"),Vec(End));
    O->SetObjectField(TEXT("hit"),HitRecord(Hit));
    if (AActor* HitActor=Hit.GetActor()) O->SetStringField(TEXT("hit_actor_class"),HitActor->GetClass()->GetPathName());
    Push(O);
}
float UParityMovement::SlideAlongSurface(const FVector& Delta,float Time,const FVector& Normal,FHitResult& Hit,bool bHandleImpact)
{
    const FVector InputNormal=Normal; // Snapshot before Super can rewrite an aliased Hit.Normal.
    AActor* HitActor=Hit.GetActor();
    const bool bEligibleHitActor=HitActor && !HitActor->HasAnyFlags(static_cast<EObjectFlags>(0x60000000u));
    const bool bPawnHit=bEligibleHitActor && HitActor->IsA(APawn::StaticClass());
    const FVector Start=UpdatedComponent?UpdatedComponent->GetComponentLocation():FVector::ZeroVector;
    FVector ForwardedDelta=Delta;
    if (bPawnHit) {
        if (!bPairedPawnSlideGuard) {
            RecordSlideDispatch(Delta,ForwardedDelta,Time,InputNormal,Hit,true,false,bHandleImpact,0.f,Start,Start);
            return 0.f;
        }
        // The native code reads Delta.Z (world Z), leaves XY unchanged, and clamps only Z >= 0.
        if (ForwardedDelta.Z>=0.0) ForwardedDelta.Z=0.0;
    }
    const float Result=Super::SlideAlongSurface(ForwardedDelta,Time,Normal,Hit,bHandleImpact);
    const FVector End=UpdatedComponent?UpdatedComponent->GetComponentLocation():Start;
    RecordSlideDispatch(Delta,ForwardedDelta,Time,InputNormal,Hit,bPawnHit,true,bHandleImpact,Result,Start,End);
    return Result;
}
bool UParityMovement::StepUp(const FVector& GravDir,const FVector& Delta,const FHitResult& Hit,FStepDownResult* OutStepDownResult)
{
    TSharedPtr<FJsonObject> Before; bool bAllowed=false;
    if (bCapture) { Before=Snapshot(TEXT("step")); bAllowed=CanStepUp(Hit); }
    const bool bResult=Super::StepUp(GravDir,Delta,Hit,OutStepDownResult);
    if (bCapture && Before)
    {
        Before->SetBoolField(TEXT("can_step_up"),bAllowed); Before->SetBoolField(TEXT("step_succeeded"),bResult);
        Before->SetArrayField(TEXT("gravity_direction"),Vec(GravDir)); Before->SetArrayField(TEXT("move_delta"),Vec(Delta));
        Before->SetObjectField(TEXT("hit"),HitRecord(Hit)); Before->SetObjectField(TEXT("after"),Snapshot(TEXT("after_step")));
        Before->SetBoolField(TEXT("computed_floor"),OutStepDownResult && OutStepDownResult->bComputedFloor);
        if (OutStepDownResult && OutStepDownResult->bComputedFloor) Before->SetObjectField(TEXT("step_floor_hit"),HitRecord(OutStepDownResult->FloorResult.HitResult));
        Push(Before.ToSharedRef());
    }
    return bResult;
}
