#include "ParityPawnSlideScenario.h"
#include "ParityGame.h"
#include "ParityMovement.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"

namespace
{
TArray<TSharedPtr<FJsonValue>> Numbers(const FVector& V)
{
    return {MakeShared<FJsonValueNumber>(V.X),MakeShared<FJsonValueNumber>(V.Y),MakeShared<FJsonValueNumber>(V.Z)};
}

bool MatchesVector(const TSharedRef<FJsonObject>& Object,const TCHAR* Field,const FVector& Expected)
{
    const TArray<TSharedPtr<FJsonValue>>* Values=nullptr;
    if (!Object->TryGetArrayField(Field,Values) || !Values || Values->Num()!=3) return false;
    return FMath::IsNearlyEqual((*Values)[0]->AsNumber(),Expected.X,1.e-8) &&
        FMath::IsNearlyEqual((*Values)[1]->AsNumber(),Expected.Y,1.e-8) &&
        FMath::IsNearlyEqual((*Values)[2]->AsNumber(),Expected.Z,1.e-8);
}

AActor* SpawnObstacle(UWorld* World,bool bPawn,const FVector& Location,UBoxComponent*& OutBox)
{
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    UClass* ActorClass=bPawn?APawn::StaticClass():AActor::StaticClass();
    AActor* Actor=World->SpawnActor<AActor>(ActorClass,FTransform(FRotator::ZeroRotator,Location),Spawn);
    if (!Actor) return nullptr;
    Actor->SetActorHiddenInGame(true);
    OutBox=NewObject<UBoxComponent>(Actor,FName(*FString::Printf(TEXT("PawnSlideObstacle_%s"),bPawn?TEXT("Pawn"):TEXT("World"))));
    if (!OutBox) { Actor->Destroy(); return nullptr; }
    Actor->SetRootComponent(OutBox);
    OutBox->SetBoxExtent(FVector(25.,180.,300.));
    OutBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    OutBox->SetCollisionObjectType(bPawn?ECC_Pawn:ECC_WorldStatic);
    OutBox->SetCollisionResponseToAllChannels(ECR_Block);
    OutBox->SetGenerateOverlapEvents(false);
    OutBox->ComponentTags.Add(bPawn?TEXT("ParitySyntheticPawnSlidePawn"):TEXT("ParitySyntheticPawnSlideNonPawn"));
    OutBox->RegisterComponent();
    Actor->SetActorLocation(Location,false,nullptr,ETeleportType::TeleportPhysics);
    return Actor;
}
}

void RunParityPawnSlideControls(AParityPlayer& Player,const FString& ReportPath)
{
    UWorld* World=Player.GetWorld();
    UParityMovement* Movement=CastChecked<UParityMovement>(Player.GetCharacterMovement());
    const FTransform OriginalTransform=Player.GetActorTransform();
    const EMovementMode OriginalMode=Movement->MovementMode;
    const FVector OriginalLocation=OriginalTransform.GetLocation();
    TArray<TSharedPtr<FJsonValue>> Cases;
    bool bAllPassed=World!=nullptr;
    int32 CaseId=0;

    for (bool bPawn : {true,false}) {
        for (bool bGuard : {false,true}) {
            for (int32 VerticalCase=0;VerticalCase<3;++VerticalCase) {
                const double DeltaZ=VerticalCase==0?40.0:(VerticalCase==1?0.0:-40.0);
                for (bool bHandleImpact : {false,true}) {
                    const double BaseX=20000.0+double(CaseId)*600.0;
                    const FVector Start(BaseX,20000.0,10000.0);
                    const FVector ApproachDelta(220.0,0.0,DeltaZ);
                    const FVector ObstacleLocation(BaseX+130.0,20000.0,10000.0);
                    auto J=MakeShared<FJsonObject>();
                    J->SetNumberField(TEXT("case"),CaseId);
                    J->SetStringField(TEXT("actor_kind"),bPawn?TEXT("engine_APawn"):TEXT("engine_AActor"));
                    J->SetStringField(TEXT("vertical_case"),DeltaZ>0?TEXT("up"):DeltaZ<0?TEXT("down"):TEXT("level"));
                    J->SetNumberField(TEXT("delta_z_cm"),DeltaZ);
                    J->SetBoolField(TEXT("guard"),bGuard);
                    J->SetBoolField(TEXT("requested_handle_impact"),bHandleImpact);

                    UBoxComponent* Box=nullptr;
                    AActor* Obstacle=World?SpawnObstacle(World,bPawn,ObstacleLocation,Box):nullptr;
                    const bool bSpawned=Obstacle && Box;
                    J->SetBoolField(TEXT("obstacle_spawned"),bSpawned);
                    bool bCasePassed=bSpawned;
                    if (bSpawned) {
                        Player.SetActorLocation(Start,false,nullptr,ETeleportType::TeleportPhysics);
                        Movement->SetMovementMode(MOVE_Flying);
                        Movement->Velocity=FVector::ZeroVector;
                        Movement->SetPairedPawnSlideGuardForDiagnostic(bGuard);

                        FCollisionQueryParams Query(SCENE_QUERY_STAT(ParityPawnSlideControl),false,&Player);
                        FHitResult SweepHit(ForceInit);
                        const FCollisionShape Shape=FCollisionShape::MakeCapsule(
                            Player.GetCapsuleComponent()->GetScaledCapsuleRadius(),
                            Player.GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
                        const bool bBlocked=World->SweepSingleByChannel(SweepHit,Start,Start+ApproachDelta,
                            FQuat::Identity,ECC_Pawn,Shape,Query);
                        const bool bExpectedHit=bBlocked && SweepHit.bBlockingHit && SweepHit.GetActor()==Obstacle;
                        J->SetBoolField(TEXT("actual_sweep_blocked"),bBlocked);
                        J->SetBoolField(TEXT("actual_sweep_hit_expected_actor"),bExpectedHit);
                        J->SetStringField(TEXT("sweep_hit_actor_class"),SweepHit.GetActor()?SweepHit.GetActor()->GetClass()->GetPathName():TEXT(""));
                        J->SetArrayField(TEXT("sweep_hit_normal"),Numbers(SweepHit.Normal));
                        J->SetNumberField(TEXT("sweep_hit_time"),SweepHit.Time);
                        bCasePassed=bCasePassed && bExpectedHit;

                        if (bExpectedHit) {
                            const bool bMovedToContact=Player.SetActorLocation(SweepHit.Location,false,nullptr,ETeleportType::TeleportPhysics);
                            J->SetBoolField(TEXT("player_moved_to_sweep_contact"),bMovedToContact);
                            const FVector ContactStart=Player.GetActorLocation();
                            const FVector SlideDelta(100.0,0.0,DeltaZ);
                            const float SlideTime=0.625f;
                            const FVector InputNormal=SweepHit.Normal;
                            Movement->BeginCollisionCapture(64);
                            const float Result=Movement->SlideAlongSurface(SlideDelta,SlideTime,InputNormal,SweepHit,bHandleImpact);
                            const TArray<TSharedPtr<FJsonValue>> Events=Movement->DrainCollisionEvents();
                            Movement->EndCollisionCapture();
                            TSharedPtr<FJsonObject> SlideEvent;
                            for (const TSharedPtr<FJsonValue>& Event:Events) {
                                if (Event.IsValid() && Event->Type==EJson::Object) {
                                    const TSharedPtr<FJsonObject> Object=Event->AsObject();
                                    FString Kind;
                                    if (Object->TryGetStringField(TEXT("kind"),Kind) && Kind==TEXT("slide")) { SlideEvent=Object; break; }
                                }
                            }
                            const bool bExpectedSuper=!(bPawn && !bGuard);
                            FVector ExpectedDelta=SlideDelta;
                            if (bPawn && bGuard && ExpectedDelta.Z>=0.0) ExpectedDelta.Z=0.0;
                            const bool bEvent=SlideEvent.IsValid();
                            bool bEventPassed=false;
                            if (bEvent) {
                                bool bRecordedPawn=false,bRecordedGuard=false,bBaseCalled=false,bRecordedHandle=false;
                                double RecordedTime=0.,RecordedFraction=0.;
                                const bool bFields=SlideEvent->TryGetBoolField(TEXT("pawn_hit"),bRecordedPawn) &&
                                    SlideEvent->TryGetBoolField(TEXT("stock_guard"),bRecordedGuard) &&
                                    SlideEvent->TryGetBoolField(TEXT("base_called"),bBaseCalled) &&
                                    SlideEvent->TryGetBoolField(TEXT("handle_impact"),bRecordedHandle) &&
                                    SlideEvent->TryGetNumberField(TEXT("time"),RecordedTime) &&
                                    SlideEvent->TryGetNumberField(TEXT("slide_fraction"),RecordedFraction);
                                bEventPassed=bFields && bRecordedPawn==bPawn && bRecordedGuard==bGuard &&
                                    bBaseCalled==bExpectedSuper && bRecordedHandle==bHandleImpact &&
                                    FMath::IsNearlyEqual(RecordedTime,double(SlideTime),1.e-8) &&
                                    FMath::IsFinite(RecordedFraction) && RecordedFraction>=0.0 && RecordedFraction<=1.0 &&
                                    MatchesVector(SlideEvent.ToSharedRef(),TEXT("input_delta"),SlideDelta) &&
                                    MatchesVector(SlideEvent.ToSharedRef(),TEXT("forwarded_delta"),ExpectedDelta) &&
                                    MatchesVector(SlideEvent.ToSharedRef(),TEXT("normal"),InputNormal);
                                SlideEvent->SetBoolField(TEXT("control_expectation_passed"),bEventPassed);
                            }
                            J->SetBoolField(TEXT("slide_event_recorded"),bEvent);
                            J->SetBoolField(TEXT("forwarding_rule_passed"),bEventPassed);
                            J->SetBoolField(TEXT("expected_base_call"),bExpectedSuper);
                            J->SetArrayField(TEXT("expected_forwarded_delta"),Numbers(ExpectedDelta));
                            J->SetNumberField(TEXT("returned_slide_fraction"),Result);
                            J->SetArrayField(TEXT("contact_start_location"),Numbers(ContactStart));
                            J->SetArrayField(TEXT("final_player_location"),Numbers(Player.GetActorLocation()));
                            if (bEvent) J->SetObjectField(TEXT("movement_dispatch"),SlideEvent);
                            bCasePassed=bCasePassed && bMovedToContact && bEventPassed;
                        }
                    }
                    if (Obstacle) Obstacle->Destroy();
                    J->SetBoolField(TEXT("passed"),bCasePassed);
                    bAllPassed=bAllPassed && bCasePassed;
                    Cases.Add(MakeShared<FJsonValueObject>(J));
                    ++CaseId;
                }
            }
        }
    }

    Movement->EndCollisionCapture();
    Movement->SetPairedPawnSlideGuardForDiagnostic(true);
    Player.RestorePose(OriginalTransform);
    Movement->SetMovementMode(OriginalMode);
    auto Report=MakeShared<FJsonObject>();
    Report->SetStringField(TEXT("mode"),TEXT("pawn-slide-controls"));
    Report->SetStringField(TEXT("scope"),TEXT("Synthetic, hidden engine APawn and AActor box obstacles in a remote control area; no actor inserted into the Adrian route."));
    Report->SetBoolField(TEXT("native_guard_constructor_default"),true);
    Report->SetStringField(TEXT("guard_semantics"),TEXT("Unknown; tests cover both byte states without assigning a game meaning."));
    Report->SetStringField(TEXT("normal_route_untouched"),TEXT("No synthetic obstacle or test branch is active unless ParityScenario=pawn-slide-controls."));
    Report->SetNumberField(TEXT("case_count"),Cases.Num());
    Report->SetArrayField(TEXT("cases"),Cases);
    Report->SetBoolField(TEXT("all_passed"),bAllPassed && Cases.Num()==24);
    Report->SetArrayField(TEXT("restored_player_location"),Numbers(Player.GetActorLocation()));
    Report->SetArrayField(TEXT("original_player_location"),Numbers(OriginalLocation));
    FString Text;
    FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Text));
    const bool bSaved=FFileHelper::SaveStringToFile(Text,*ReportPath,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    FPlatformMisc::RequestExitWithStatus(false,bSaved && bAllPassed && Cases.Num()==24?0:2);
}
