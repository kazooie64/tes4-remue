#include "ParityCollisionExport.h"
#include "Chaos/Convex.h"
#include "Components/BoxComponent.h"
#include "ProceduralMeshComponent.h"
#include "PhysicsEngine/BodySetup.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "GameFramework/Actor.h"

namespace {
TArray<TSharedPtr<FJsonValue>> Vec(const FVector& V) {
    return {MakeShared<FJsonValueNumber>(V.X),MakeShared<FJsonValueNumber>(V.Y),MakeShared<FJsonValueNumber>(V.Z)};
}
TSharedRef<FJsonObject> TransformJson(const FTransform& T) {
    auto O=MakeShared<FJsonObject>(); const FQuat Q=T.GetRotation();
    O->SetArrayField(TEXT("translation"),Vec(T.GetTranslation())); O->SetArrayField(TEXT("scale"),Vec(T.GetScale3D()));
    O->SetArrayField(TEXT("rotation_xyzw"),{MakeShared<FJsonValueNumber>(Q.X),MakeShared<FJsonValueNumber>(Q.Y),MakeShared<FJsonValueNumber>(Q.Z),MakeShared<FJsonValueNumber>(Q.W)}); return O;
}
}
void ParityExportCollisionIfRequested(AActor* Actor) {
    FString Path; if (!Actor || !FParse::Value(FCommandLine::Get(),TEXT("ParityCollisionExport="),Path) || Path.IsEmpty()) return;
    TArray<UPrimitiveComponent*> Components; Actor->GetComponents<UPrimitiveComponent>(Components);
    auto Root=MakeShared<FJsonObject>(); TArray<TSharedPtr<FJsonValue>> Bodies;
    for (UPrimitiveComponent* Component:Components) {
        bool bBody=false; for (const FName Tag:Component->ComponentTags) if (Tag.ToString().StartsWith(TEXT("ParityBody:"))) bBody=true;
        if (!bBody) continue;
        auto Body=MakeShared<FJsonObject>(); Body->SetStringField(TEXT("component"),Component->GetName());
        Body->SetObjectField(TEXT("component_transform"),TransformJson(Component->GetComponentTransform()));
        TArray<TSharedPtr<FJsonValue>> Tags; for (const FName Tag:Component->ComponentTags) Tags.Add(MakeShared<FJsonValueString>(Tag.ToString()));
        Body->SetArrayField(TEXT("tags"),Tags);
        if (UBoxComponent* Box=Cast<UBoxComponent>(Component)) {
            Body->SetStringField(TEXT("kind"),TEXT("box")); Body->SetArrayField(TEXT("half_extents_local"),Vec(Box->GetUnscaledBoxExtent()));
        } else if (UProceduralMeshComponent* Mesh=Cast<UProceduralMeshComponent>(Component)) {
            Body->SetStringField(TEXT("kind"),TEXT("convex_body")); TArray<TSharedPtr<FJsonValue>> Hulls;
            UBodySetup* Setup=Mesh->GetBodySetup(); Body->SetBoolField(TEXT("body_setup_present"),Setup!=nullptr);
            if (Setup) for (const FKConvexElem& Elem:Setup->AggGeom.ConvexElems) {
                auto Hull=MakeShared<FJsonObject>(); Hull->SetObjectField(TEXT("element_transform"),TransformJson(Elem.GetTransform()));
                const Chaos::FConvex* Convex=Elem.GetChaosConvexMesh().GetReference(); Hull->SetBoolField(TEXT("cooked_mesh_present"),Convex!=nullptr);
                if (Convex) {
                    Hull->SetNumberField(TEXT("margin"),Convex->GetMarginf()); TArray<TSharedPtr<FJsonValue>> Vertices,Planes;
                    for (int32 I=0;I<Convex->NumVertices();++I) { const auto P=Convex->GetVertex(I); Vertices.Add(MakeShared<FJsonValueArray>(Vec(FVector(P.X,P.Y,P.Z)))); }
                    for (int32 I=0;I<Convex->NumPlanes();++I) { Chaos::FVec3 N,P; Convex->GetPlaneNX(I,N,P); auto Plane=MakeShared<FJsonObject>(); Plane->SetArrayField(TEXT("point"),Vec(FVector(P.X,P.Y,P.Z))); Plane->SetArrayField(TEXT("normal"),Vec(FVector(N.X,N.Y,N.Z))); Planes.Add(MakeShared<FJsonValueObject>(Plane)); }
                    Hull->SetArrayField(TEXT("vertices_local"),Vertices); Hull->SetArrayField(TEXT("planes_local"),Planes);
                }
                Hulls.Add(MakeShared<FJsonValueObject>(Hull));
            }
            Body->SetArrayField(TEXT("hulls"),Hulls);
        } else { Body->SetStringField(TEXT("kind"),TEXT("unsupported")); }
        Bodies.Add(MakeShared<FJsonValueObject>(Body));
    }
    Root->SetStringField(TEXT("schema"),TEXT("parity-collision-export-v1")); Root->SetStringField(TEXT("coordinate_space"),TEXT("component-local; apply element then component transform")); Root->SetArrayField(TEXT("bodies"),Bodies);
    FString Json; FJsonSerializer::Serialize(Root,TJsonWriterFactory<>::Create(&Json));
    if (!FFileHelper::SaveStringToFile(Json,*Path)) {
        UE_LOG(LogTemp,Error,TEXT("Could not write collision export: %s"),*Path);
    } else {
        UE_LOG(LogTemp,Display,TEXT("Collision export wrote %d bodies to %s"),Bodies.Num(),*Path);
    }
}
