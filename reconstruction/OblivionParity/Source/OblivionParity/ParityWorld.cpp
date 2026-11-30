#include "ParityWorld.h"
#include "AloysPackageModel.h"
#include "ParityCollisionExport.h"
#include "Chaos/Convex.h"
#include "PhysicsEngine/BodySetup.h"
#include "ParityState.h"
#include "ParityPlacedActor.h"
#include "ParityTerrain.h"
#include "ParityAtlas.h"
#include "ParityOwnershipDecision.h"
#include "Containers/StringConv.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Math/RotationMatrix.h"
#include "ProceduralMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"

namespace
{
FString CanonicalItemBaseKey(FString BaseKey)
{
    int32 Colon=INDEX_NONE;
    if (BaseKey.FindChar(TEXT(':'),Colon)) {
        const FString Plugin=BaseKey.Left(Colon);
        FString Local=BaseKey.Mid(Colon+1).ToUpper();
        if (Local.Len()==8) Local=Local.Right(6);
        return Plugin+TEXT(":")+Local;
    }
    BaseKey.ToUpperInline();
    if (BaseKey.StartsWith(TEXT("0X"))) BaseKey.RightChopInline(2);
    if (BaseKey.Len()==8) BaseKey=BaseKey.Right(6);
    if (BaseKey.Len()==6) return TEXT("Oblivion.esm:")+BaseKey;
    return BaseKey;
}

bool ApplyWinningItemMetadata(FParityTarget& Target)
{
    if (Target.Action!=TEXT("Take")) return false;
    FString Json;
    if (!FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/TEXT("ParityData/item-metadata.json")))) return false;
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) || !Root.IsValid()) return false;
    const TArray<TSharedPtr<FJsonValue>>* Items=nullptr;
    if (!Root->TryGetArrayField(TEXT("items"),Items) || !Items) return false;
    const FString BaseKey=CanonicalItemBaseKey(Target.BaseKey);
    for (const TSharedPtr<FJsonValue>& Value:*Items)
    {
        const TSharedPtr<FJsonObject> Row=Value->AsObject();
        if (!Row || Row->GetStringField(TEXT("base"))!=BaseKey) continue;
        double Weight=0.,Price=0.;
        if (!Row->TryGetNumberField(TEXT("weight"),Weight) || !Row->TryGetNumberField(TEXT("value"),Price) ||
            !FMath::IsFinite(Weight) || !FMath::IsFinite(Price) || Weight<0. || Weight>100000. ||
            Price<0. || Price>double(MAX_int32) || Price!=FMath::FloorToDouble(Price)) return false;
        Target.Weight=float(Weight); Target.Value=int32(Price); Target.bHasItemMetadata=true;
        return true;
    }
    return false;
}

bool HasAtlasSourceGeometry(const FString& Cell)
{
    FString Json; TSharedPtr<FJsonObject> Index;
    if (!FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/mesh-index.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Index) || !Index.IsValid()) return false;
    const TArray<TSharedPtr<FJsonValue>>* Entries=nullptr;
    if (!Index->TryGetArrayField(TEXT("entries"),Entries) || !Entries) return false;
    FString File;
    for (const auto& Value:*Entries) {
        const auto Row=Value->AsObject();
        if (Row && Row->GetStringField(TEXT("cell"))==Cell && Row->TryGetStringField(TEXT("file"),File)) break;
    }
    if (File.IsEmpty() || File.Contains(TEXT("/")) || File.Contains(TEXT(".."))) return false;
    const FString Root=FPaths::ProjectContentDir()/TEXT("ParityData/Atlas");
    return FPaths::FileExists(Root/File) && FPaths::FileExists(Root/(File.LeftChop(4)+TEXT(".json")));
}

bool HasRohssanSourceDefinition()
{
    FString Json; TSharedPtr<FJsonObject> Root;
    if (!FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/placed-trainers.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) || !Root.IsValid()) return false;
    FString Cell; const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;
    if (!Root->TryGetStringField(TEXT("source_cell"),Cell) || Cell!=TEXT("Oblivion.esm:02C170") ||
        !Root->TryGetArrayField(TEXT("entries"),Rows) || !Rows) return false;
    int32 Matches=0;
    for (const auto& Value:*Rows) {
        const auto Row=Value->AsObject(); if (!Row) return false;
        FString Ref,Base,Name,Action,RowCell;
        if (Row->TryGetStringField(TEXT("ref"),Ref) && Ref==TEXT("Oblivion.esm:01D15A")) {
            ++Matches;
            if (!Row->TryGetStringField(TEXT("base"),Base) || Base!=TEXT("Oblivion.esm:01C14C") ||
                !Row->TryGetStringField(TEXT("name"),Name) || Name!=TEXT("Rohssan") ||
                !Row->TryGetStringField(TEXT("action"),Action) || Action!=TEXT("Talk") ||
                !Row->TryGetStringField(TEXT("cell"),RowCell) || RowCell!=Cell) return false;
            const TArray<TSharedPtr<FJsonValue>>* Pos=nullptr;
            if (!Row->TryGetArrayField(TEXT("tes_position"),Pos) || !Pos || Pos->Num()!=3) return false;
            for (const auto& V:*Pos) { double N=0.; if (!V.IsValid() || !V->TryGetNumber(N) || !FMath::IsFinite(N)) return false; }
        }
    }
    return Matches==1;
}

bool IsUlfgarSourceCell(const FString& Key)
{
    return Key == TEXT("Oblivion.esm:0308D3") || Key == TEXT("Atlas:Oblivion.esm:0308D3");
}

FString CanonicalPlacedActorRef(FString Key)
{
    int32 Colon = INDEX_NONE;
    if (!Key.FindChar(TEXT(':'), Colon)) return Key.ToUpper();
    FString Local = Key.Mid(Colon + 1).ToUpper();
    int32 FirstSignificant = 0;
    while (FirstSignificant < Local.Len() - 1 && Local[FirstSignificant] == TEXT('0')) ++FirstSignificant;
    return Key.Left(Colon).ToLower() + TEXT(":") + Local.Mid(FirstSignificant);
}

bool IsSavedPlacedActorDead(const UParityState* State, const FString& RefKey)
{
    if (!State) return false;
    const FString Canonical = CanonicalPlacedActorRef(RefKey);
    const FParityNPC* Saved = State->GetSnapshot().NPCs.FindByPredicate([&](const FParityNPC& NPC)
    {
        return CanonicalPlacedActorRef(NPC.RefKey) == Canonical;
    });
    return Saved && (Saved->bDead || Saved->Health <= 0.f);
}

bool ReadMuseumUnaSourceDefinition(FString& OutRefKey, FString& OutBaseKey, FString& OutName, FVector& OutPositionUE)
{
    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *(FPaths::ProjectContentDir() / TEXT("ParityData/placed-actors.json")))) return false;
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid()) return false;
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!Root->TryGetArrayField(TEXT("actors"), Rows) || !Rows) return false;
    int32 Matches = 0;
    for (const auto& Value : *Rows)
    {
        const TSharedPtr<FJsonObject> Row = Value->AsObject();
        if (!Row) return false;
        FString Cell;
        if (!Row->TryGetStringField(TEXT("cell"), Cell) || Cell != TEXT("Oblivion.esm:012317")) continue;
        if (++Matches != 1 || !Row->TryGetStringField(TEXT("ref"), OutRefKey) || OutRefKey != TEXT("Oblivion.esm:01586E") ||
            !Row->TryGetStringField(TEXT("base"), OutBaseKey) || OutBaseKey != TEXT("Oblivion.esm:01559E") ||
            !Row->TryGetStringField(TEXT("display_name"), OutName) || OutName != TEXT("Una Armina") ||
            Row->GetStringField(TEXT("signature")) != TEXT("ACHR") ||
            Row->GetStringField(TEXT("editor_id")) != TEXT("SEUnaArminaRef") ||
            Row->GetNumberField(TEXT("source_record_offset")) != 35072095.0 ||
            Row->GetStringField(TEXT("greeting_info")) != TEXT("Oblivion.esm:0412C7") ||
            Row->GetStringField(TEXT("stage_action")) != TEXT("setstage SE38 10")) return false;
        const TArray<TSharedPtr<FJsonValue>>* Pos = nullptr;
        if (!Row->TryGetArrayField(TEXT("position_tes"), Pos) || !Pos || Pos->Num() != 3) return false;
        double XYZ[3] = {};
        for (int32 I = 0; I < 3; ++I)
            if (!(*Pos)[I].IsValid() || !(*Pos)[I]->TryGetNumber(XYZ[I]) || !FMath::IsFinite(XYZ[I])) return false;
        OutPositionUE = FVector(XYZ[0], -XYZ[1], XYZ[2]) * 1.42875 - FParityAtlas::CellOrigin(Cell);
        if (OutPositionUE.ContainsNaN()) return false;
    }
    return Matches == 1;
}

bool ReadUlfgarSourceDefinition(const FString& Cell, FString& OutRefKey, FString& OutBaseKey,
                                FString& OutCellKey, FTransform& OutTransform, float& OutHealth)
{
    if (Cell != TEXT("Oblivion.esm:0308D3")) return false;
    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *(FPaths::ProjectContentDir() / TEXT("ParityData/placed-actor-source.json")))) return false;
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid()) return false;
    const TSharedPtr<FJsonObject>* ActorRow = nullptr;
    if (!Root->TryGetObjectField(TEXT("actor"), ActorRow) || !ActorRow || !ActorRow->IsValid()) return false;
    FString Signature, EditorId, WinningPlugin, WinningPluginHash;
    if (!(*ActorRow)->TryGetStringField(TEXT("reference_key"), OutRefKey) ||
        !(*ActorRow)->TryGetStringField(TEXT("base_key"), OutBaseKey) ||
        !(*ActorRow)->TryGetStringField(TEXT("cell_key"), OutCellKey) ||
        !(*ActorRow)->TryGetStringField(TEXT("signature"), Signature) ||
        !(*ActorRow)->TryGetStringField(TEXT("reference_editor_id"), EditorId) ||
        !(*ActorRow)->TryGetStringField(TEXT("winning_plugin"), WinningPlugin) ||
        !(*ActorRow)->TryGetStringField(TEXT("winning_plugin_sha256"), WinningPluginHash) ||
        OutRefKey != TEXT("Oblivion.esm:00BC82") || OutBaseKey != TEXT("Oblivion.esm:00A27B") ||
        OutCellKey != Cell || Signature != TEXT("ACHR") || EditorId != TEXT("UlfgarFogEyeRef") ||
        WinningPlugin != TEXT("Oblivion.esm") || WinningPluginHash != TEXT("a26e21ea8c3041f8737ffb3a266129dedb7f8a88590625ecfecd5eb7f66b4a70") ||
        (*ActorRow)->GetNumberField(TEXT("winning_offset")) != 31475883.0 ||
        !(*ActorRow)->TryGetNumberField(TEXT("initial_health"), OutHealth) || !FMath::IsFinite(OutHealth) || OutHealth <= 0.f) return false;
    const TArray<TSharedPtr<FJsonValue>>* SourceTransform = nullptr;
    if (!(*ActorRow)->TryGetArrayField(TEXT("source_transform"), SourceTransform) ||
        !SourceTransform || SourceTransform->Num() != 6) return false;
    double Values[6] = {};
    for (int32 Index = 0; Index < 6; ++Index)
    {
        if (!(*SourceTransform)[Index].IsValid() || !(*SourceTransform)[Index]->TryGetNumber(Values[Index]) ||
            !FMath::IsFinite(Values[Index])) return false;
    }
    if (!FMath::IsNearlyZero(Values[3]) || !FMath::IsNearlyZero(Values[4]) || !FMath::IsNearlyZero(Values[5])) return false;
    const FVector Position = FVector(Values[0], -Values[1], Values[2]) * 1.42875 - FParityAtlas::CellOrigin(Cell);
    OutTransform = FTransform(FRotator::ZeroRotator, Position);
    return OutTransform.IsValid();
}
}

AParityWorld::AParityWorld()
{
    PrimaryActorTick.bCanEverTick = true;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}
bool AParityWorld::CanLoadCell(const FString& Key) const
{
    const bool bSupported = Key == TEXT("TamrielLandscape") || Key == TEXT("MuseumInspection") || Key == TEXT("0002C1C1") ||
        Key == TEXT("ElvenGardensStreet") || Key == TEXT("Oblivion.esm:0560A4") || Key == TEXT("DLCBattlehornCastle.esp:00131F") ||
        (Key.StartsWith(TEXT("Atlas:")) && FParityAtlas::HasCell(Key.Mid(6)));
    if (!bSupported) return false;
    if (Key.StartsWith(TEXT("Atlas:"))) {
        const FString Cell=Key.Mid(6);
        if ((Cell==TEXT("Oblivion.esm:01BD20") || Cell==TEXT("Oblivion.esm:02C170") ||
             Cell==TEXT("Oblivion.esm:012317")) && !HasAtlasSourceGeometry(Cell)) return false;
        if (Cell==TEXT("Oblivion.esm:02C170") && !HasRohssanSourceDefinition()) return false;
        if (Cell==TEXT("Oblivion.esm:012317")) { FString Ref,Base,Name; FVector Position; if (!ReadMuseumUnaSourceDefinition(Ref,Base,Name,Position)) return false; }
    }
    if (!IsUlfgarSourceCell(Key)) return true;
    if (SourcedActorFailureModeForScenario == 1) return false; // Isolated missing-source rejection control.
    FString RefKey, BaseKey, CellKey;
    FTransform SourceTransform;
    float InitialHealth = 0.f;
    return ReadUlfgarSourceDefinition(TEXT("Oblivion.esm:0308D3"), RefKey, BaseKey, CellKey, SourceTransform, InitialHealth);
}
bool AParityWorld::CanLoadSnapshotCell(const FParitySnapshot& Snapshot) const
{
    if (!CanLoadCell(Snapshot.PlayerCell)) return false;
    for (const FParityNPC& NPC : Snapshot.NPCs)
        if (!UParityState::IsValidPlacedNPCRecord(NPC)) return false;
    return true;
}

AParityPlacedActor* AParityWorld::FindPlacedActor(const FString& RefKey) const
{
    for (AParityPlacedActor* Actor : SourcedActors)
        if (IsValid(Actor) && Actor->RefKey == RefKey) return Actor;
    return nullptr;
}

bool AParityWorld::CapturePlacedActors()
{
    UParityState* State = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
    if (!State) return false;
    if (IsUlfgarSourceCell(CurrentCellKey) && !FindPlacedActor(TEXT("Oblivion.esm:00BC82"))) return false;
    TArray<FParityNPC> Records;
    for (AParityPlacedActor* Actor : SourcedActors)
    {
        if (!IsValid(Actor) || Actor->IsActorBeingDestroyed()) return false;
        if (!Actor->bPersistenceBound) continue;
        const FParityNPC Record = Actor->CapturePersistenceRecord();
        if (!UParityState::IsValidPlacedNPCRecord(Record)) return false;
        Records.Add(Record);
    }
    for (const FParityNPC& Record : Records)
        if (!State->SetNPC(Record)) return false;
    return true;
}

void AParityWorld::SetSourcedActorFailureModeForScenario(int32 Mode)
{
    FString Scenario;
    if (FParse::Value(FCommandLine::Get(), TEXT("ParityScenario="), Scenario) && Scenario == TEXT("actor-capture-retry"))
        SourcedActorFailureModeForScenario = FMath::Clamp(Mode, 0, 2);
}

void AParityWorld::ClearCell()
{
    if (AloysActor) { AloysActor->Destroy(); AloysActor = nullptr; }
    if (AloysMarker) { AloysMarker->Destroy(); AloysMarker = nullptr; }
    bAloysRuntimeEnabled = false;
    bAloysPackageDataReady = false;
    AloysPackageDataError.Empty();
    AloysPackageSource.Reset();
    AloysDistanceThresholds.Empty();
    CurrentWorldspaceKey.Empty();
    for (AParityPlacedActor* Actor : SourcedActors) if (IsValid(Actor)) Actor->Destroy();
    SourcedActors.Empty();
    if(Terrain) { Terrain->Destroy(); Terrain=nullptr; }
    for (UActorComponent* C : BuiltComponents) if (C) C->DestroyComponent();
    BuiltComponents.Empty(); Targets.Empty(); AtlasVisualDoorRefs.Empty();
}
FTransform AParityWorld::LoadCell(const FString& Key, bool bCaptureActorState)
{
    bLastCellLoadSucceeded = false;
    if (!CanLoadCell(Key)) return FTransform::Identity;
    if (bCaptureActorState && !CapturePlacedActors()) return FTransform::Identity;
    if (bCaptureActorState && !CaptureAloysActor()) return FTransform::Identity;
    if (PendingSourcedActor) return FTransform::Identity;
    if (IsUlfgarSourceCell(Key) && !PrepareSourcedPlacedActor(TEXT("Oblivion.esm:0308D3")))
        return FTransform::Identity;

    ClearCell(); CurrentCellKey = Key;
    FTransform Arrival = FTransform::Identity;
    if (Key == TEXT("TamrielLandscape")) {
        Terrain=GetWorld()->SpawnActor<AParityTerrain>();
        if(!Terrain || !Terrain->InitializeTerrain(FVector(71856.96875,103224.2578125,7953.2490234375))) {
            if(Terrain) Terrain->Destroy(); Terrain=nullptr; return FTransform::Identity;
        }
        CurrentWorldspaceKey = TEXT("Oblivion.esm:00003C");
        if (!AddAloysScheduleReferences())
        {
            const FString Error = AloysPackageDataError.IsEmpty() ? TEXT("aloys_source_or_spawn_failed") : AloysPackageDataError;
            ClearCell();
            AloysPackageDataError = Error;
            return FTransform::Identity;
        }
        Arrival=FTransform(FRotator::ZeroRotator,FVector(0,0,130));
    }
    else if (Key == TEXT("MuseumInspection")) Arrival=BuildMuseumInspection();
    else if (Key == TEXT("0002C1C1")) Arrival=BuildAdrian();
    else if (Key == TEXT("ElvenGardensStreet")) Arrival=BuildStreet();
    else if (Key.StartsWith(TEXT("Atlas:"))) Arrival=BuildAtlasCell(Key.Mid(6));
    else Arrival=BuildControlCell(Key);

    if (PendingSourcedActor)
    {
        PendingSourcedActor->Destroy();
        PendingSourcedActor = nullptr;
        return FTransform::Identity;
    }
    if (IsUlfgarSourceCell(Key) && !FindPlacedActor(TEXT("Oblivion.esm:00BC82")))
        return FTransform::Identity;
    if (Arrival.ContainsNaN()) return FTransform::Identity;
    bLastCellLoadSucceeded = true;
    return Arrival;
}
void AParityWorld::AddBox(FVector Center, FVector Size, bool bCollision, bool bVisible)
{
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!Cube) return;
    UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
    C->SetStaticMesh(Cube); C->SetupAttachment(RootComponent); C->RegisterComponent();
    C->SetWorldLocation(Center); C->SetWorldScale3D(Size / 100.f); C->SetHiddenInGame(!bVisible);
    C->SetCollisionEnabled(bCollision ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
    if (bCollision) { C->SetCollisionProfileName(TEXT("BlockAll")); C->ComponentTags.Add(TEXT("ParityProxy")); }
    BuiltComponents.Add(C);
}
void AParityWorld::AddTarget(const FParityTarget& T, FVector Size)
{
    FParityTarget Resolved=T; ApplyWinningItemMetadata(Resolved);
    Targets.Add(Resolved); const int32 Previous=BuiltComponents.Num(); AddBox(Resolved.Location, Size, false);
    if (BuiltComponents.Num()>Previous) BuiltComponents.Last()->ComponentTags.Add(FName(*(TEXT("TargetRef:")+Resolved.RefKey)));
}
bool AParityWorld::AddAppleVisualTarget(const FParityTarget& T, const FRotator& Rotation, float SourceScale)
{
    TArray<uint8> Packed;
    const FString MeshPath=FPaths::ProjectContentDir()/TEXT("ParityData/apple01-render.bin");
    if (!FFileHelper::LoadFileToArray(Packed,*MeshPath) || Packed.Num()<16 ||
        Packed[0]!='P' || Packed[1]!='W' || Packed[2]!='A' || Packed[3]!='1') return false;
    uint32 N=0,M=0,Reserved=0;
    FMemory::Memcpy(&N,Packed.GetData()+4,4); FMemory::Memcpy(&M,Packed.GetData()+8,4); FMemory::Memcpy(&Reserved,Packed.GetData()+12,4);
    const uint64 Need=16ull+uint64(N)*32ull+uint64(M)*4ull;
    if (N!=640 || M!=2748 || Reserved!=0 || M%3 || Need!=uint64(Packed.Num()) || !FMath::IsFinite(SourceScale) || SourceScale<=0) return false;
    TArray<FVector> Vertices,Normals; TArray<FVector2D> UV; TArray<int32> Indices;
    Vertices.Reserve(N); Normals.Reserve(N); UV.Reserve(N); Indices.Reserve(M);
    const uint8* Cursor=Packed.GetData()+16;
    for (uint32 I=0; I<N; ++I) {
        float V[8]; FMemory::Memcpy(V,Cursor,sizeof(V)); Cursor+=sizeof(V);
        for (float Component:V) if (!FMath::IsFinite(Component)) return false;
        Vertices.Emplace(V[0],V[1],V[2]); Normals.Emplace(V[3],V[4],V[5]); UV.Emplace(V[6],V[7]);
    }
    for (uint32 I=0; I<M; ++I) {
        uint32 Index=0; FMemory::Memcpy(&Index,Cursor,4); Cursor+=4;
        if (Index>=N) return false;
        Indices.Add(int32(Index));
    }
    if (!AppleDiffuseTexture) {
        TArray<uint8> Png;
        if (!FFileHelper::LoadFileToArray(Png,*(FPaths::ProjectContentDir()/TEXT("ParityData/apple01-diffuse.png")))) return false;
        AppleDiffuseTexture=FImageUtils::ImportBufferAsTexture2D(Png);
        if (!AppleDiffuseTexture || AppleDiffuseTexture->GetSizeX()!=256 || AppleDiffuseTexture->GetSizeY()!=256) { AppleDiffuseTexture=nullptr; return false; }
        AppleDiffuseTexture->SRGB=true; AppleDiffuseTexture->UpdateResource();
    }
    UMaterialInterface* Base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/ParityMaterials/M_ArchiveDiffuse.M_ArchiveDiffuse"));
    if (!Base) return false;
    UProceduralMeshComponent* Mesh=NewObject<UProceduralMeshComponent>(this);
    Mesh->ComponentTags.Add(FName(*(TEXT("TargetRef:")+T.RefKey)));
    Mesh->ComponentTags.Add(TEXT("SourceMeshSHA256:c8c242de0d2761901d5536df9ac22650a85e07e8efb241a897df836674dd8725"));
    Mesh->ComponentTags.Add(TEXT("SourceDiffuseDDS_SHA256:9de1459c5e8f08cece9183d28f97054fa6739b898ccd54856fef30281b737f30"));
    Mesh->ComponentTags.Add(TEXT("CandidateMaterial:exact-source-albedo-only"));
    Mesh->SetupAttachment(RootComponent); Mesh->RegisterComponent();
    Mesh->CreateMeshSection(0,Vertices,Indices,Normals,UV,TArray<FColor>(),TArray<FProcMeshTangent>(),false);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetWorldLocation(T.Location);
    Mesh->SetWorldRotation(Rotation); // Converter already inverted the verified exporter axis swap and triangle winding.
    Mesh->SetWorldScale3D(FVector(100.f*SourceScale)); // source positions are meters; Unreal world units are centimeters.
    UMaterialInstanceDynamic* Material=UMaterialInstanceDynamic::Create(Base,Mesh);
    if (!Material) { Mesh->DestroyComponent(); return false; }
    Material->SetTextureParameterValue(TEXT("DiffuseMap"),AppleDiffuseTexture);
    Mesh->SetMaterial(0,Material);
    BuiltComponents.Add(Mesh); FParityTarget Resolved=T; ApplyWinningItemMetadata(Resolved); Targets.Add(Resolved);
    UE_LOG(LogTemp,Log,TEXT("Apple visual loaded ref=%s vertices=%d triangles=%d material=%s diffuse=%dx%d collision=off"),
        *T.RefKey,Vertices.Num(),Indices.Num()/3,*Base->GetPathName(),AppleDiffuseTexture->GetSizeX(),AppleDiffuseTexture->GetSizeY());
    return true;
}
bool AParityWorld::AddCheeseVisualTarget(const FParityTarget& T, const FRotator& Rotation, float SourceScale)
{
    TArray<uint8> Packed;
    const FString MeshPath=FPaths::ProjectContentDir()/TEXT("ParityData/SM_cheese01-render.bin");
    if (!FFileHelper::LoadFileToArray(Packed,*MeshPath) || Packed.Num()<16 ||
        Packed[0]!='P' || Packed[1]!='W' || Packed[2]!='A' || Packed[3]!='1') return false;
    uint32 N=0,M=0,Reserved=0;
    FMemory::Memcpy(&N,Packed.GetData()+4,4); FMemory::Memcpy(&M,Packed.GetData()+8,4); FMemory::Memcpy(&Reserved,Packed.GetData()+12,4);
    const uint64 Need=16ull+uint64(N)*32ull+uint64(M)*4ull;
    if (N!=1320 || M!=7356 || Reserved!=0 || M%3 || Need!=uint64(Packed.Num()) || !FMath::IsFinite(SourceScale) || SourceScale<=0) return false;
    TArray<FVector> Vertices,Normals; TArray<FVector2D> UV; TArray<int32> Indices;
    Vertices.Reserve(N); Normals.Reserve(N); UV.Reserve(N); Indices.Reserve(M);
    const uint8* Cursor=Packed.GetData()+16;
    for (uint32 I=0; I<N; ++I) {
        float V[8]; FMemory::Memcpy(V,Cursor,sizeof(V)); Cursor+=sizeof(V);
        for (float Component:V) if (!FMath::IsFinite(Component)) return false;
        Vertices.Emplace(V[0],V[1],V[2]); Normals.Emplace(V[3],V[4],V[5]); UV.Emplace(V[6],V[7]);
    }
    for (uint32 I=0; I<M; ++I) {
        uint32 Index=0; FMemory::Memcpy(&Index,Cursor,4); Cursor+=4;
        if (Index>=N) return false;
        Indices.Add(int32(Index));
    }
    if (!CheeseDiffuseTexture) {
        TArray<uint8> Png;
        if (!FFileHelper::LoadFileToArray(Png,*(FPaths::ProjectContentDir()/TEXT("ParityData/T_cheese01_D.png")))) return false;
        CheeseDiffuseTexture=FImageUtils::ImportBufferAsTexture2D(Png);
        if (!CheeseDiffuseTexture || CheeseDiffuseTexture->GetSizeX()!=256 || CheeseDiffuseTexture->GetSizeY()!=512) { CheeseDiffuseTexture=nullptr; return false; }
        CheeseDiffuseTexture->SRGB=true; CheeseDiffuseTexture->UpdateResource();
    }
    UMaterialInterface* Base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/ParityMaterials/M_ArchiveDiffuse.M_ArchiveDiffuse"));
    if (!Base) return false;
    UProceduralMeshComponent* Mesh=NewObject<UProceduralMeshComponent>(this);
    Mesh->ComponentTags.Add(FName(*(TEXT("TargetRef:")+T.RefKey)));
    Mesh->ComponentTags.Add(TEXT("SourceMeshSHA256:498a376f6f7555a13a12d90fd54a7e9483db9e911ee452ef51105f0c1024b43e"));
    Mesh->ComponentTags.Add(TEXT("SourceDiffuseDDS_SHA256:6c2240232feb1769e470cd5050afae369bc98e877b0445100f03ff63652f8704"));
    Mesh->ComponentTags.Add(TEXT("CandidateMaterial:exact-source-albedo-only"));
    Mesh->SetupAttachment(RootComponent); Mesh->RegisterComponent();
    Mesh->CreateMeshSection(0,Vertices,Indices,Normals,UV,TArray<FColor>(),TArray<FProcMeshTangent>(),false);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetWorldLocation(T.Location);
    Mesh->SetWorldRotation(Rotation);
    Mesh->SetWorldScale3D(FVector(100.f*SourceScale)); // PWA1 local positions are meters; Unreal world units are centimeters.
    UMaterialInstanceDynamic* Material=UMaterialInstanceDynamic::Create(Base,Mesh);
    if (!Material) { Mesh->DestroyComponent(); return false; }
    Material->SetTextureParameterValue(TEXT("DiffuseMap"),CheeseDiffuseTexture);
    Mesh->SetMaterial(0,Material);
    BuiltComponents.Add(Mesh); FParityTarget Resolved=T; ApplyWinningItemMetadata(Resolved); Targets.Add(Resolved);
    UE_LOG(LogTemp,Log,TEXT("Cheese visual loaded ref=%s vertices=%d triangles=%d yaw=%.3f material=%s diffuse=%dx%d collision=off"),
        *T.RefKey,Vertices.Num(),Indices.Num()/3,Rotation.Yaw,*Base->GetPathName(),CheeseDiffuseTexture->GetSizeX(),CheeseDiffuseTexture->GetSizeY());
    return true;
}
static FVector JsonVec(const TArray<TSharedPtr<FJsonValue>>& A)
{
    return A.Num() >= 3 ? FVector(A[0]->AsNumber(), A[1]->AsNumber(), A[2]->AsNumber()) : FVector::ZeroVector;
}
static bool InstallArchivedHull(UProceduralMeshComponent* Mesh, int32 HullIndex, const TSharedPtr<FJsonObject>& Shape,
                               bool bLocal, const FTransform& LocalToWorld)
{
    const TSharedPtr<FJsonObject>* Cooked=nullptr;
    if (!Shape || !Shape->TryGetObjectField(bLocal ? TEXT("cooked_hull_local") : TEXT("cooked_hull_world"),Cooked) || !Cooked || !Cooked->IsValid()) return false;
    const TArray<TSharedPtr<FJsonValue>> *V=nullptr,*P=nullptr,*F=nullptr,*Original=nullptr;
    double Margin=0;
    if (!(*Cooked)->TryGetArrayField(TEXT("vertices"),V) || !(*Cooked)->TryGetArrayField(TEXT("planes"),P) ||
        !(*Cooked)->TryGetArrayField(TEXT("faces"),F) || !(*Cooked)->TryGetNumberField(TEXT("margin"),Margin) || Margin!=0 ||
        !Shape->TryGetArrayField(TEXT("vertices_world_ue_cm"),Original) || V->Num()<4 || P->Num()<4 || P->Num()!=F->Num() || V->Num()!=Original->Num()) return false;
    TArray<Chaos::FConvex::FVec3Type> Vertices; TArray<Chaos::FConvex::FPlaneType> Planes; TArray<TArray<int32>> Faces;
    for (const auto& Value:*V) {
        const auto& A=Value->AsArray(); if (A.Num()!=3) return false; FVector Point=JsonVec(A);
        if (!FMath::IsFinite(Point.X) || !FMath::IsFinite(Point.Y) || !FMath::IsFinite(Point.Z)) return false;
        const FVector WorldPoint = bLocal ? LocalToWorld.TransformPosition(Point) : Point;
        bool bFound=false; for (const auto& Source:*Original) if (WorldPoint.Equals(JsonVec(Source->AsArray()),0.001)) { bFound=true; break; }
        if (!bFound) return false;
        Vertices.Emplace(float(Point.X),float(Point.Y),float(Point.Z));
    }
    for (int32 I=0; I<P->Num(); ++I) {
        const auto& A=(*P)[I]->AsArray(); const auto& Loop=(*F)[I]->AsArray(); if (A.Num()!=6 || Loop.Num()<3) return false;
        for (const auto& N:A) if (!FMath::IsFinite(N->AsNumber())) return false;
        Chaos::FConvex::FVec3Type Point(float(A[0]->AsNumber()),float(A[1]->AsNumber()),float(A[2]->AsNumber()));
        Chaos::FConvex::FVec3Type Normal(float(A[3]->AsNumber()),float(A[4]->AsNumber()),float(A[5]->AsNumber()));
        if (Normal.SizeSquared()<0.99f || Normal.SizeSquared()>1.01f) return false;
        Planes.Emplace(Point,Normal); TArray<int32>& Face=Faces.AddDefaulted_GetRef();
        for (const auto& Item:Loop) { double Number=Item->AsNumber(); if (!FMath::IsFinite(Number) || Number<0 || Number>=Vertices.Num() || Number!=FMath::FloorToDouble(Number)) return false; Face.Add(int32(Number)); }
    }
    UBodySetup* Setup=Mesh->GetBodySetup();
    if (!Setup || !Setup->AggGeom.ConvexElems.IsValidIndex(HullIndex)) return false;
    Chaos::FConvexPtr CookedMesh(new Chaos::FConvex(MoveTemp(Planes),MoveTemp(Faces),MoveTemp(Vertices)));
    if (CookedMesh->GetMarginf()!=float(Margin)) return false;
    Setup->AggGeom.ConvexElems[HullIndex].SetConvexMeshObject(MoveTemp(CookedMesh),FKConvexElem::EConvexDataUpdateMethod::UpdateConvexDataOnlyIfMissing);
    return true;
}
FTransform AParityWorld::BuildAdrian()
{
    // GLB render meshes are the archived visual placements; they do not imply collision parity.
    TArray<uint8> Packed;
    if (FFileHelper::LoadFileToArray(Packed, *(FPaths::ProjectContentDir() / TEXT("ParityData/world-adrian-render.bin"))) && Packed.Num()>=12 &&
        Packed[0]=='P' && Packed[1]=='W' && Packed[2]=='R' && Packed[3]=='2')
    {
        uint32 N=0, M=0; FMemory::Memcpy(&N,Packed.GetData()+4,4); FMemory::Memcpy(&M,Packed.GetData()+8,4);
        const uint64 Need=12ull+uint64(N)*24ull+uint64(M)*4ull;
        if (Need==uint64(Packed.Num()) && N<2000000 && M<6000000)
        {
            TArray<FVector> Vertices, Normals; TArray<int32> Indices; Vertices.Reserve(N); Normals.Reserve(N); Indices.Reserve(M);
            const uint8* P=Packed.GetData()+12;
            for (uint32 I=0; I<N; ++I) {
                float V[6]; FMemory::Memcpy(V,P,sizeof(V)); P+=sizeof(V);
                Vertices.Emplace(V[0],V[1],V[2]); Normals.Emplace(V[3],V[4],V[5]);
            }
            for (uint32 I=0; I<M; ++I) { uint32 Index; FMemory::Memcpy(&Index,P,4); P+=4; Indices.Add(int32(Index)); }
            UProceduralMeshComponent* Visual=NewObject<UProceduralMeshComponent>(this); Visual->SetupAttachment(RootComponent); Visual->RegisterComponent();
            Visual->CreateMeshSection(0,Vertices,Indices,Normals,TArray<FVector2D>(),TArray<FColor>(),TArray<FProcMeshTangent>(),false);
            Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision); BuiltComponents.Add(Visual);
        }
    }
    // Invisible proxy enclosure. Selected cooked convex pieces below are from the archived build.
    AddBox(FVector(100, -250, -325), FVector(1200, 1500, 40), true, false);
    AddBox(FVector(-500, -250, -80), FVector(30, 1500, 490), true, false);
    AddBox(FVector(700, -250, -80), FVector(30, 1500, 490), true, false);
    AddBox(FVector(100, 500, -80), FVector(1200, 30, 490), true, false);
    AddBox(FVector(-300, -1000, -80), FVector(400, 30, 490), true, false);
    AddBox(FVector(400, -1000, -80), FVector(600, 30, 490), true, false);
    FString Json;
    TSharedPtr<FJsonObject> Data;
    if (FFileHelper::LoadFileToString(Json, *(FPaths::ProjectContentDir() / TEXT("ParityData/world-adrian.json"))) &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Data) && Data.IsValid())
    {
        const TArray<TSharedPtr<FJsonValue>>* Shapes = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Bodies = nullptr;
        if (Data->TryGetArrayField(TEXT("shapes"), Shapes))
        {
            // Old documents without body metadata remain readable as single-shape bodies.
            Data->TryGetArrayField(TEXT("collision_bodies"), Bodies);
            const int32 BodyCount = Bodies ? Bodies->Num() : Shapes->Num();
            int32 NextShape = 0;
            for (int32 BodyIndex=0; BodyIndex<BodyCount; ++BodyIndex)
            {
                TSharedPtr<FJsonObject> Body = Bodies ? (*Bodies)[BodyIndex]->AsObject() : nullptr;
                const int32 First = Body ? int32(Body->GetNumberField(TEXT("shape_first"))) : BodyIndex;
                const int32 Count = Body ? int32(Body->GetNumberField(TEXT("shape_count"))) : 1;
                if (First != NextShape || Count < 1 || First + Count > Shapes->Num())
                {
                    UE_LOG(LogTemp, Error, TEXT("Invalid Adrian collision body range %d"), BodyIndex); break;
                }
                NextShape = First + Count;
                auto FirstShape = (*Shapes)[First]->AsObject();
                if (!FirstShape) continue;
                const FString Kind = FirstShape->GetStringField(TEXT("kind"));
                const TSharedPtr<FJsonObject>* Placement = nullptr;
                FString Mobility;
                const bool bStaticPlacement = Body && Body->TryGetObjectField(TEXT("placement_source"), Placement) &&
                    Placement && Placement->IsValid() && (*Placement)->TryGetStringField(TEXT("component_mobility"), Mobility) &&
                    Mobility == TEXT("Static");
                UPrimitiveComponent* Component = nullptr;
                if (Kind == TEXT("box") && Count == 1)
                {
                    const TArray<TSharedPtr<FJsonValue>>* V = nullptr;
                    if (!FirstShape->TryGetArrayField(TEXT("vertices_world_ue_cm"), V) || V->Num()!=8) continue;
                    const FVector A=JsonVec((*V)[0]->AsArray()), X=JsonVec((*V)[4]->AsArray())-A;
                    const FVector Y=JsonVec((*V)[2]->AsArray())-A, Z=JsonVec((*V)[1]->AsArray())-A;
                    if (X.IsNearlyZero() || Y.IsNearlyZero() || Z.IsNearlyZero()) continue;
                    UBoxComponent* Box=NewObject<UBoxComponent>(this);
                    Box->SetupAttachment(RootComponent);
                    if (bStaticPlacement) Box->SetMobility(EComponentMobility::Static);
                    Box->SetBoxExtent(FVector(X.Size(),Y.Size(),Z.Size())*0.5, false);
                    Box->SetRelativeLocation((A+JsonVec((*V)[7]->AsArray()))*0.5);
                    Box->SetRelativeRotation(FRotationMatrix::MakeFromXY(X,Y).Rotator());
                    Box->RegisterComponent(); Component=Box;
                }
                else if (Kind == TEXT("convex"))
                {
                    const TSharedPtr<FJsonObject>* Pose = nullptr;
                    const bool bLocal = Body && Body->TryGetObjectField(TEXT("local_hull_pose"), Pose) && Pose && Pose->IsValid();
                    FTransform LocalToWorld = FTransform::Identity;
                    if (bLocal)
                    {
                        const TArray<TSharedPtr<FJsonValue>>* Origin = nullptr;
                        double Yaw = 0;
                        if (!(*Pose)->TryGetArrayField(TEXT("location_cm"), Origin) || Origin->Num()!=3 ||
                            !(*Pose)->TryGetNumberField(TEXT("yaw_degrees"), Yaw) || !FMath::IsFinite(Yaw))
                        {
                            UE_LOG(LogTemp, Error, TEXT("Invalid archived convex pose for body %d"), BodyIndex);
                            continue;
                        }
                        LocalToWorld = FTransform(FRotator(0, Yaw, 0), JsonVec(*Origin));
                    }
                    TArray<TArray<FVector>> Hulls; bool bValid=true;
                    for (int32 Local=0; Local<Count; ++Local)
                    {
                        auto Shape=(*Shapes)[First+Local]->AsObject(); const TArray<TSharedPtr<FJsonValue>>* V=nullptr;
                        if (!Shape || Shape->GetStringField(TEXT("kind")) != TEXT("convex") ||
                            !Shape->TryGetArrayField(TEXT("vertices_world_ue_cm"), V) || V->Num()<4) { bValid=false; break; }
                        TArray<FVector>& Hull=Hulls.AddDefaulted_GetRef();
                        for (const auto& Vertex:*V)
                        {
                            const FVector WorldPoint = JsonVec(Vertex->AsArray());
                            Hull.Add(bLocal ? LocalToWorld.InverseTransformPosition(WorldPoint) : WorldPoint);
                        }
                    }
                    if (!bValid) continue;
                    UProceduralMeshComponent* Mesh=NewObject<UProceduralMeshComponent>(this);
                    Mesh->SetupAttachment(RootComponent);
                    if (bLocal) Mesh->SetRelativeTransform(LocalToWorld);
                    if (bStaticPlacement) Mesh->SetMobility(EComponentMobility::Static);
                    Mesh->RegisterComponent();
                    Mesh->bUseComplexAsSimpleCollision=false;
                    for (const auto& Hull:Hulls) Mesh->AddCollisionConvexMesh(Hull);
                    int32 InstalledHulls = 0;
                    for (int32 Local=0; Local<Count; ++Local)
                    {
                        const auto Shape = (*Shapes)[First+Local]->AsObject();
                        if (!bLocal && !Shape->HasField(TEXT("cooked_hull_world"))) continue;
                        if (InstallArchivedHull(Mesh, Local, Shape, bLocal, LocalToWorld)) ++InstalledHulls;
                        else UE_LOG(LogTemp, Error, TEXT("Archived convex unavailable for body %d hull %d"), BodyIndex, Local);
                    }
                    if (InstalledHulls)
                    {
                        Mesh->RecreatePhysicsState();
                        Mesh->ComponentTags.Add(FName(*FString::Printf(TEXT("RetailCookedHullCount:%d"), InstalledHulls)));
                    }
                    Component=Mesh;
                }
                if (!Component) continue;
                Component->ComponentTags.Add(FName(*FString::Printf(TEXT("ParityBody:%02d"),BodyIndex)));
                Component->ComponentTags.Add(FName(*FString::Printf(TEXT("ParityShapeRange:%02d-%02d"),First,First+Count-1)));
                // A compound hit identifies its body, not an individual hull.
                if (Count==1) Component->ComponentTags.Add(FName(*FString::Printf(TEXT("ParityShape:%02d"),First)));
                FName Source;
                if (Body)
                {
                    const FString Name=Body->GetStringField(TEXT("name"));
                    if (Name.StartsWith(TEXT("SM_Groundfloor_Floor_"))) Source=TEXT("CookedFloor");
                    else if (Name==TEXT("SM_Groundfloor_Column_H_02")) Source=TEXT("CookedColumn");
                    else if (Name==TEXT("PracticePad01")) Source=TEXT("CookedPracticePad");
                    else if (Name==TEXT("SM_castlelight02")) Source=TEXT("CookedCastleLight");
                    else if (Name==TEXT("PracticeMat01")) Source=TEXT("CookedPracticeMat");
                    else if (Name==TEXT("WeaponRackHanging01")) Source=TEXT("CookedWeaponRack");
                    else Source=TEXT("CookedBody");
                }
                else
                {
                    Source=First<5?TEXT("CookedFloor"):First<11?TEXT("CookedColumn"):
                        First<13?TEXT("CookedPracticePad"):TEXT("CookedCastleLight");
                }
                Component->ComponentTags.Add(Source);
                if (Body) {
                    Component->ComponentTags.Add(FName(*(TEXT("Placement:")+Body->GetStringField(TEXT("name")))));
                    Component->ComponentTags.Add(FName(*(TEXT("PlacementRef:")+Body->GetStringField(TEXT("ref_id")))));
                }
                Component->SetCollisionProfileName(TEXT("BlockAll")); Component->SetHiddenInGame(true); BuiltComponents.Add(Component);
            }
            if (NextShape != Shapes->Num()) UE_LOG(LogTemp, Error, TEXT("Adrian collision bodies do not cover all shapes"));
        }
        const TArray<TSharedPtr<FJsonValue>>* Placements = nullptr;
        if (Data->TryGetArrayField(TEXT("placements"), Placements)) for (const auto& Value : *Placements)
        {
            auto O=Value->AsObject(); if (!O) continue;
            FString PlacementRole=O->GetStringField(TEXT("role")); FString Ref=O->GetStringField(TEXT("ref_id"));
            if (PlacementRole != TEXT("pickup") && PlacementRole != TEXT("npc") && Ref != TEXT("0002C1E6")) continue;
            const auto& P=O->GetArrayField(TEXT("position")); FVector G=JsonVec(P);
            FParityTarget T; T.RefKey=Ref; T.BaseKey=O->GetStringField(TEXT("base_id")); T.DisplayName=O->GetStringField(TEXT("name"));
            T.Location=FVector(G.X*100., G.Z*100., G.Y*100.);
            if (PlacementRole==TEXT("pickup"))
            {
                if (const UGameInstance* GI=GetGameInstance()) if (const UParityState* S=GI->GetSubsystem<UParityState>())
                    if (S->GetSnapshot().CollectedRefs.Contains(Ref) || S->GetSnapshot().Inventory.ContainsByPredicate([&](const FParityItem& I){return I.RefKey==Ref;})) continue;
                T.Action=TEXT("Take"); T.PromptAction=TEXT("Steal"); T.OwnerKey=TEXT("Oblivion.esm:00016057"); T.Radius=25;
                if (Ref==TEXT("0003EFE7")) {
                    const FVector RotationRadians=JsonVec(O->GetArrayField(TEXT("tes_rotation")));
                    const FRotator VisualRotation(FMath::RadiansToDegrees(-RotationRadians.Y),
                        FMath::RadiansToDegrees(RotationRadians.Z),FMath::RadiansToDegrees(RotationRadians.X));
                    if (!AddCheeseVisualTarget(T,VisualRotation,float(O->GetNumberField(TEXT("scale"))))) AddTarget(T,FVector(24,24,16));
                } else AddTarget(T,FVector(24,24,16));
            }
            else if (PlacementRole==TEXT("npc")) { T.Action=TEXT("Talk"); T.PromptAction=TEXT("Talk"); T.Location.Z+=85; T.Radius=45; AddTarget(T,FVector(55,40,170)); }
            else { T.Action=TEXT("Door"); T.PromptAction=TEXT("Open"); T.DestinationCell=TEXT("ElvenGardensStreet"); T.Radius=80; AddTarget(T,FVector(100,15,220)); }
        }
    }
    ParityExportCollisionIfRequested(this);
    return FTransform(FRotator(0,91.67,0),FVector(-37.456,-751.165,-211.8663));
}
FTransform AParityWorld::BuildStreet()
{
    // Exterior is a navigable placeholder, not an extracted streetscape.
    AddBox(FVector(0,0,-20),FVector(1500,1500,40));
    AddBox(FVector(0,550,150),FVector(1500,30,300));
    AddBox(FVector(-750,0,150),FVector(30,1100,300));
    AddBox(FVector(750,0,150),FVector(30,1100,300));
    FParityTarget T; T.RefKey=TEXT("0002C3CA"); T.BaseKey=TEXT("0003725E"); T.DisplayName=TEXT("Adrian Decanius' House"); T.Action=TEXT("Door"); T.PromptAction=TEXT("Open"); T.DestinationCell=TEXT("0002C1C1"); T.Location=FVector(0,530,110); T.Radius=85; AddTarget(T,FVector(110,20,220));
    return FTransform(FRotator(0,-90,0),FVector(0,350,96));
}
FTransform AParityWorld::BuildControlCell(const FString& Key)
{
    FString Json; TSharedPtr<FJsonObject> Data;
    if (!FFileHelper::LoadFileToString(Json, *(FPaths::ProjectContentDir() / TEXT("ParityData/world-controls.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Data) || !Data.IsValid()) return FTransform::Identity;
    const TArray<TSharedPtr<FJsonValue>>* Cells=nullptr;
    if (!Data->TryGetArrayField(TEXT("cells"), Cells)) return FTransform::Identity;
    for (const auto& V : *Cells)
    {
        auto Cell=V->AsObject(); if (!Cell || Cell->GetStringField(TEXT("key")) != Key) continue;
        const auto& Entries=Cell->GetArrayField(TEXT("placements"));
        if (Entries.IsEmpty()) return FTransform::Identity;
        FVector Origin=JsonVec(Entries[0]->AsObject()->GetArrayField(TEXT("xyz_tes"))) * 1.42875; Origin.Y=-Origin.Y;
        // Coordinates are shifted by one common origin; relative positions remain source placements.
        AddBox(FVector(-250,350,-20),FVector(1600,1600,40));
        AddBox(FVector(-1050,350,150),FVector(30,1600,300));
        AddBox(FVector(550,350,150),FVector(30,1600,300));
        AddBox(FVector(-250,-450,150),FVector(1600,30,300));
        AddBox(FVector(-250,1150,150),FVector(1600,30,300));
        for (const auto& Entry : Entries)
        {
            auto O=Entry->AsObject(); if (!O) continue;
            FParityTarget T; T.RefKey=O->GetStringField(TEXT("ref")); T.BaseKey=O->GetStringField(TEXT("base"));
            T.OwnerKey=O->GetStringField(TEXT("effective_owner")); T.DisplayName=TEXT("Apple"); T.Action=TEXT("Take");
            // This predicted prompt has no retail action comparison yet.
            T.PromptAction=(T.OwnerKey.IsEmpty() || T.OwnerKey==TEXT("Oblivion.esm:000007")) ? TEXT("Take") : TEXT("Steal");
            T.Location=JsonVec(O->GetArrayField(TEXT("xyz_tes")))*1.42875; T.Location.Y=-T.Location.Y; T.Location=T.Location-Origin+FVector(0,0,100); T.Radius=25;
            if (const UGameInstance* GI=GetGameInstance()) if (const UParityState* State=GI->GetSubsystem<UParityState>())
                if (State->GetSnapshot().CollectedRefs.Contains(T.RefKey) || State->GetSnapshot().Inventory.ContainsByPredicate([&](const FParityItem& I){return I.RefKey==T.RefKey;})) continue;
            const bool bCountsArmsApple=T.BaseKey==TEXT("Oblivion.esm:03365D") &&
                (T.RefKey==TEXT("Oblivion.esm:0564EE") || T.RefKey==TEXT("Oblivion.esm:0564D0"));
            if (!bCountsArmsApple || !AddAppleVisualTarget(T)) AddTarget(T,FVector(24,24,24));
        }
        return FTransform(FRotator(0,90,0),FVector(0,-180,96));
    }
    return FTransform::Identity;
}
bool AParityWorld::LoadAtlasGeometry(const FString& Cell)
{
    FString Json; TSharedPtr<FJsonObject> Index;
    if (!FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/mesh-index.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Index) || !Index.IsValid()) return false;
    FString File;
    for (const auto& V : Index->GetArrayField(TEXT("entries"))) { auto O=V->AsObject(); if (O && O->GetStringField(TEXT("cell"))==Cell) { File=O->GetStringField(TEXT("file")); break; } }
    if (!LoadAtlasMeshFile(Cell,File,false)) return false;
    FString Receipt; TSharedPtr<FJsonObject> Metadata;
    if (File.EndsWith(TEXT(".bin")) && FFileHelper::LoadFileToString(Receipt,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas")/(File.LeftChop(4)+TEXT(".json")))) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Receipt),Metadata) && Metadata.IsValid())
    {
        const TArray<TSharedPtr<FJsonValue>>* Entries=nullptr;
        if (Metadata->TryGetArrayField(TEXT("placements"),Entries)) for (const auto& Value : *Entries)
        {
            auto O=Value->AsObject(); FString Kind,Ref;
            if (O && O->TryGetStringField(TEXT("signature"),Kind) && Kind==TEXT("DOOR") && O->TryGetStringField(TEXT("ref"),Ref)) AtlasVisualDoorRefs.Add(Ref);
        }
    }
    return true;
}
bool AParityWorld::LoadAtlasMeshFile(const FString& Cell, const FString& File, bool bItem)
{
    if (File.IsEmpty() || File.Contains(TEXT("/")) || File.Contains(TEXT(".."))) return false;
    TArray<uint8> Data;
    if (!FFileHelper::LoadFileToArray(Data,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas")/File)) || Data.Num()<16 ||
        Data[0]!='P' || Data[1]!='W' || Data[2]!='R' || (Data[3]!='3' && Data[3]!='4')) return false;
    const bool bExpanded=Data[3]=='4'; if (bExpanded && Data.Num()<20) return false;
    uint32 N=0,M=0,T=0,A=0; FMemory::Memcpy(&N,Data.GetData()+4,4); FMemory::Memcpy(&M,Data.GetData()+8,4); FMemory::Memcpy(&T,Data.GetData()+12,4);
    if (bExpanded) FMemory::Memcpy(&A,Data.GetData()+16,4); else A=M-T;
    const uint64 Header=bExpanded?20ull:16ull;
    if (N>2000000 || M>6000000 || T>M || A>M-T || T%3 || A%3 || (Header+uint64(N)*32ull+uint64(M)*4ull)!=uint64(Data.Num())) return false;
    TArray<FVector> Vertices,Normals; TArray<FVector2D> UV; TArray<int32> Textured,Other,Props;
    Vertices.Reserve(N); Normals.Reserve(N); UV.Reserve(N); const uint8* Cursor=Data.GetData()+Header;
    for (uint32 I=0;I<N;++I) { float V[8]; FMemory::Memcpy(V,Cursor,sizeof(V)); Cursor+=sizeof(V); Vertices.Emplace(V[0],V[1],V[2]); Normals.Emplace(V[3],V[4],V[5]); UV.Emplace(V[6],V[7]); }
    for (uint32 I=0;I<M;++I) { uint32 K; FMemory::Memcpy(&K,Cursor,4); Cursor+=4; if (K>=N) return false; (I<T?Textured:(I<T+A?Other:Props)).Add(int32(K)); }
    UProceduralMeshComponent* Mesh=NewObject<UProceduralMeshComponent>(this);
    Mesh->ComponentTags.Add(bItem ? TEXT("ArchivedItem") : TEXT("ArchivedGeometry")); Mesh->ComponentTags.Add(FName(*Cell)); Mesh->ComponentTags.Add(FName(*(TEXT("SourceFile:")+File)));
    Mesh->SetupAttachment(RootComponent); Mesh->RegisterComponent(); Mesh->bUseComplexAsSimpleCollision=true;
    if (!Textured.IsEmpty())
    {
        Mesh->CreateMeshSection(0,Vertices,Textured,Normals,UV,TArray<FColor>(),TArray<FProcMeshTangent>(),true);
        UMaterialInterface* Base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/ParityMaterials/M_ArchiveDiffuse.M_ArchiveDiffuse"));
        UTexture2D* Tex=LoadObject<UTexture2D>(nullptr,TEXT("/Game/ParityMaterials/T_InteriorFloorStone01.T_InteriorFloorStone01"));
        if (Base && Tex) { UMaterialInstanceDynamic* Material=UMaterialInstanceDynamic::Create(Base,Mesh); Material->SetTextureParameterValue(TEXT("DiffuseMap"),Tex); Mesh->SetMaterial(0,Material); }
    }
    if (!Other.IsEmpty()) Mesh->CreateMeshSection(1,Vertices,Other,Normals,UV,TArray<FColor>(),TArray<FProcMeshTangent>(),true);
    if (!Props.IsEmpty()) Mesh->CreateMeshSection(2,Vertices,Props,Normals,UV,TArray<FColor>(),TArray<FProcMeshTangent>(),false);
    Mesh->SetCollisionProfileName(TEXT("BlockAll")); BuiltComponents.Add(Mesh); return true;
}
bool AParityWorld::LoadAtlasActors(const FString& Cell)
{
    FString Json; TSharedPtr<FJsonObject> Root;
    if (!FFileHelper::LoadFileToString(Json, *(FPaths::ProjectContentDir() / TEXT("ParityData/placed-actors.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid()) return false;
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!Root->TryGetArrayField(TEXT("actors"), Rows) || !Rows) return false;
    int32 SourceRows = 0;
    int32 Added = 0;
    for (const auto& Value : *Rows)
    {
        const TSharedPtr<FJsonObject> Row = Value->AsObject();
        if (!Row) return false;
        FString Ref, Base, RowCell, Name, Signature;
        if (!Row->TryGetStringField(TEXT("cell"), RowCell) || RowCell != Cell) continue;
        if (++SourceRows != 1 || !Row->TryGetStringField(TEXT("ref"), Ref) ||
            !Row->TryGetStringField(TEXT("base"), Base) || !Row->TryGetStringField(TEXT("display_name"), Name) ||
            !Row->TryGetStringField(TEXT("signature"), Signature) || Signature != TEXT("ACHR")) return false;
        FVector ActorLocation = FVector::ZeroVector;
        if (Cell == TEXT("Oblivion.esm:0308D3"))
        {
            FString SourceRef, SourceBase, SourceCell; FTransform SourceTransform; float SourceHealth = 0.f;
            if (Ref != TEXT("Oblivion.esm:00BC82") || Base != TEXT("Oblivion.esm:00A27B") || Name != TEXT("Ulfgar Fog-Eye") ||
                Row->GetStringField(TEXT("editor_id")) != TEXT("UlfgarFogEyeRef") ||
                Row->GetNumberField(TEXT("source_record_offset")) != 31475883.0 ||
                !ReadUlfgarSourceDefinition(Cell, SourceRef, SourceBase, SourceCell, SourceTransform, SourceHealth) ||
                SourceRef != Ref || SourceBase != Base || SourceCell != Cell) return false;
            ActorLocation = SourceTransform.GetLocation();
            const AParityPlacedActor* Actor = PendingSourcedActor ? PendingSourcedActor.Get() : FindPlacedActor(Ref);
            if (!Actor || Actor->RefKey != Ref || Actor->BaseKey != Base || Actor->SourceCellKey != Cell) return false;
            if (Actor->bDiagnosticDead || Actor->PersistedHealth <= 0.f) continue;
        }
        else if (Cell == TEXT("Oblivion.esm:012317"))
        {
            FString SourceRef, SourceBase, SourceName;
            if (!ReadMuseumUnaSourceDefinition(SourceRef, SourceBase, SourceName, ActorLocation) ||
                Ref != SourceRef || Base != SourceBase || Name != SourceName) return false;
            const UParityState* State = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
            if (IsSavedPlacedActorDead(State, Ref)) continue;
        }
        else return false;
        FParityTarget T;
        ++Added;
        T.RefKey = Ref; T.BaseKey = Base; T.DisplayName = Name; T.Action = TEXT("Talk");
        T.PromptAction = TEXT("Talk"); T.Radius = 45.f; T.Location = ActorLocation + FVector(0,0,85);
        AddTarget(T, FVector(55,40,170));
    }
    if (SourceRows == 0) return true;
    return Added <= 1 && (Cell == TEXT("Oblivion.esm:0308D3") || Cell == TEXT("Oblivion.esm:012317"));
}

bool AParityWorld::LoadAtlasTrainers(const FString& Cell)
{
    if (Cell!=TEXT("Oblivion.esm:02C170")) return true;
    FString Json; TSharedPtr<FJsonObject> Root;
    if (!FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/placed-trainers.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) || !Root.IsValid()) return false;
    FString SourceCell; const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;
    if (!Root->TryGetStringField(TEXT("source_cell"),SourceCell) || SourceCell!=Cell ||
        !Root->TryGetArrayField(TEXT("entries"),Rows) || !Rows) return false;
    int32 Added=0;
    for (const auto& Value:*Rows) {
        const auto Row=Value->AsObject(); if (!Row) return false;
        FString Ref,Base,Name,Action,RowCell;
        if (!Row->TryGetStringField(TEXT("ref"),Ref) || Ref!=TEXT("Oblivion.esm:01D15A")) continue;
        if (++Added!=1 || !Row->TryGetStringField(TEXT("base"),Base) || Base!=TEXT("Oblivion.esm:01C14C") ||
            !Row->TryGetStringField(TEXT("name"),Name) || Name!=TEXT("Rohssan") ||
            !Row->TryGetStringField(TEXT("action"),Action) || Action!=TEXT("Talk") ||
            !Row->TryGetStringField(TEXT("cell"),RowCell) || RowCell!=Cell) return false;
        const TArray<TSharedPtr<FJsonValue>>* Pos=nullptr;
        if (!Row->TryGetArrayField(TEXT("tes_position"),Pos) || !Pos || Pos->Num()!=3) return false;
        double XYZ[3]={};
        for (int32 I=0;I<3;++I) if (!(*Pos)[I].IsValid() || !(*Pos)[I]->TryGetNumber(XYZ[I]) || !FMath::IsFinite(XYZ[I])) return false;
        FParityTarget T; T.RefKey=Ref; T.BaseKey=Base; T.DisplayName=Name; T.Action=Action; T.PromptAction=TEXT("Talk"); T.Radius=45.f;
        T.Location=FVector(XYZ[0],-XYZ[1],XYZ[2])*1.42875-FParityAtlas::CellOrigin(Cell)+FVector(0,0,85);
        AddTarget(T,FVector(55,40,170));
    }
    return Added==1;
}

void AParityWorld::LoadAtlasItems(const FString& Cell)
{
    FString Json; TSharedPtr<FJsonObject> Data;
    if (!FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/placed-items.json"))) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Data) || !Data.IsValid()) return;
    for (const auto& V : Data->GetArrayField(TEXT("cells")))
    {
        auto C=V->AsObject(); if (!C || C->GetStringField(TEXT("cell"))!=Cell) continue;
        for (const auto& ItemValue : C->GetArrayField(TEXT("items")))
        {
            auto O=ItemValue->AsObject(); if (!O) continue; FParityTarget T;
            T.RefKey=O->GetStringField(TEXT("ref")); T.BaseKey=O->GetStringField(TEXT("base")); T.DisplayName=O->GetStringField(TEXT("name"));
            FString CellOwner,CellOwnerType,RefOwner,RefOwnerType;
            const bool bHasCellOwner=C->TryGetStringField(TEXT("owner"),CellOwner);
            const bool bHasCellOwnerType=C->TryGetStringField(TEXT("owner_type"),CellOwnerType);
            const bool bHasReferenceOwner=O->TryGetStringField(TEXT("reference_owner"),RefOwner);
            const bool bHasReferenceOwnerType=O->TryGetStringField(TEXT("reference_owner_type"),RefOwnerType);
            T.OwnerKey=CellOwner;
            const bool bHasOwnershipMetadata=ParityOwnership::CanResolveManifestOwnership(
                bHasReferenceOwner,bHasReferenceOwnerType,bHasCellOwner,bHasCellOwnerType,
                std::string(TCHAR_TO_UTF8(*RefOwner)),std::string(TCHAR_TO_UTF8(*RefOwnerType)),
                std::string(TCHAR_TO_UTF8(*CellOwner)),std::string(TCHAR_TO_UTF8(*CellOwnerType)));
            if (bHasOwnershipMetadata)
            {
                const auto Ownership=ParityOwnership::Resolve(
                    std::string(TCHAR_TO_UTF8(*RefOwner)),std::string(TCHAR_TO_UTF8(*RefOwnerType)),
                    std::string(TCHAR_TO_UTF8(*CellOwner)),std::string(TCHAR_TO_UTF8(*CellOwnerType)));
                T.OwnerKey=FString(UTF8_TO_TCHAR(Ownership.EffectiveOwner.c_str()));
                if (Ownership.PromptAction==ParityOwnership::Prompt::Take) T.PromptAction=TEXT("Take");
                else if (Ownership.PromptAction==ParityOwnership::Prompt::Steal) T.PromptAction=TEXT("Steal");
                else T.PromptAction=TEXT("Steal"); // Preserve the legacy action for player/faction/unknown owners; legality is unresolved.
            }
            else T.PromptAction=TEXT("Steal"); // Old manifest behavior; old files have no owner-type metadata.
            if (const UGameInstance* GI=GetGameInstance()) if (const UParityState* State=GI->GetSubsystem<UParityState>()) if (State->GetSnapshot().CollectedRefs.Contains(T.RefKey)) continue;
            FVector P=JsonVec(O->GetArrayField(TEXT("xyz"))); P.Y=-P.Y; T.Location=P*1.42875-FParityAtlas::CellOrigin(Cell);
            T.Action=TEXT("Take"); T.Radius=14;
            FString RecordType;
            if (O->TryGetStringField(TEXT("record_type"),RecordType) && RecordType==TEXT("BOOK"))
            {
                double SkillIndex=INDEX_NONE;
                if (!O->TryGetNumberField(TEXT("book_skill_index"),SkillIndex) || SkillIndex<0 || SkillIndex>=21 || SkillIndex!=FMath::FloorToDouble(SkillIndex)) continue;
                T.Action=TEXT("ReadBook"); T.PromptAction=TEXT("Read"); T.DisplayName=TEXT("Book"); T.BookSkillIndex=int32(SkillIndex);
                O->TryGetStringField(TEXT("source_edid"),T.BookSourceEditorId);
                FString File; O->TryGetStringField(TEXT("mesh"),File);
                if (LoadAtlasMeshFile(Cell,File,true)) Targets.Add(T); else AddTarget(T,FVector(13,13,13));
                continue;
            }
            ApplyWinningItemMetadata(T);
            if (T.RefKey==TEXT("Oblivion.esm:0370ED") && T.BaseKey==TEXT("Oblivion.esm:01D5BF"))
            {
                FString Action, Signature, BaseSignature, EditorId;
                O->TryGetStringField(TEXT("action"),Action);
                O->TryGetStringField(TEXT("source_signature"),Signature);
                O->TryGetStringField(TEXT("base_signature"),BaseSignature);
                O->TryGetStringField(TEXT("editor_id"),EditorId);
                if (Action==TEXT("RestBed") && Signature==TEXT("REFR") &&
                    BaseSignature==TEXT("FURN") && EditorId==TEXT("BedrollSideEntry"))
                {
                    // The exact legacy placed bed is already visible in the sourced room mesh.
                    // Keep only an interaction target here; do not add a fictional proxy mesh.
                    T.Action=TEXT("RestBed"); T.PromptAction=TEXT("Sleep"); T.Radius=85.f;
                    Targets.Add(T);
                }
                continue;
            }
            if (T.RefKey==TEXT("Oblivion.esm:03FE91") && T.BaseKey==TEXT("Oblivion.esm:03365D"))
            {
                FVector RotationRadians=FVector::ZeroVector;
                const TArray<TSharedPtr<FJsonValue>>* RotationValues=nullptr;
                if (O->TryGetArrayField(TEXT("tes_rotation"),RotationValues) && RotationValues->Num()>=3)
                    RotationRadians=JsonVec(*RotationValues);
                double Scale=1.0; O->TryGetNumberField(TEXT("scale"),Scale);
                const FRotator VisualRotation(FMath::RadiansToDegrees(-RotationRadians.Y),
                    FMath::RadiansToDegrees(RotationRadians.Z)-90.0,FMath::RadiansToDegrees(RotationRadians.X));
                T.Radius=25.f;
                if (AddAppleVisualTarget(T,VisualRotation,float(Scale))) continue;
                AddTarget(T,FVector(13,13,13));
                continue;
            }
            FString File; O->TryGetStringField(TEXT("mesh"),File);
            if (LoadAtlasMeshFile(Cell,File,true)) Targets.Add(T); else AddTarget(T,FVector(13,13,13));
        }
    }
}
FTransform AParityWorld::BuildAtlasCell(const FString& Cell)
{
    const FVector Origin=FParityAtlas::CellOrigin(Cell);
    const TArray<FParityPortal> Links=FParityAtlas::InCell(Cell);
    const bool bWaterfront=Cell==TEXT("Oblivion.esm:005F4E");
    if (bWaterfront)
    {
        const FVector OriginTES(Origin.X/1.42875,-Origin.Y/1.42875,Origin.Z/1.42875);
        Terrain=GetWorld()->SpawnActor<AParityTerrain>();
        if (!Terrain || !Terrain->InitializeTerrain(OriginTES)) { if (Terrain) Terrain->Destroy(); Terrain=nullptr; return FTransform::Identity; }
    }
    float MinX=-400, MaxX=400, MinY=-400, MaxY=400;
    for (const FParityPortal& Link : Links)
    {
        const FVector P=Link.Source-Origin;
        MinX=FMath::Min(MinX,float(P.X-300)); MaxX=FMath::Max(MaxX,float(P.X+300));
        MinY=FMath::Min(MinY,float(P.Y-300)); MaxY=FMath::Max(MaxY,float(P.Y+300));
    }
    // A flat inspection plane connects placements; it is not the archived terrain or building.
    const bool bGeometryLoaded=bWaterfront ? LoadAtlasMeshFile(Cell,TEXT("bloated-float-exterior-geographic.bin"),false) : LoadAtlasGeometry(Cell);
    if (!bGeometryLoaded)
    {
        if (bWaterfront) return FTransform::Identity;
        AddBox(FVector((MinX+MaxX)/2,(MinY+MaxY)/2,-20),FVector(MaxX-MinX,MaxY-MinY,40));
    }
    if (Cell==TEXT("Oblivion.esm:01BD20") || Cell==TEXT("Oblivion.esm:02C170")) {
        if (!bGeometryLoaded) return FTransform::Identity;
    }
    LoadAtlasItems(Cell);
    if (!LoadAtlasTrainers(Cell) || !LoadAtlasActors(Cell)) return FTransform::Identity;
    for (const FParityPortal& Link : Links)
    {
        FParityTarget T; T.RefKey=Link.RefKey; T.BaseKey=Link.BaseKey;
        T.DisplayName=Link.DestinationName.IsEmpty()? Link.DestinationCellKey : Link.DestinationName;
        T.Action=TEXT("Door"); T.PromptAction=TEXT("Open"); T.DestinationCell=TEXT("Atlas:")+Link.DestinationCellKey;
        T.Location=Link.Source-Origin+FVector(0,0,100); T.Radius=85;
        if (AtlasVisualDoorRefs.Contains(T.RefKey)) Targets.Add(T); else AddTarget(T,FVector(100,20,200));
    }
    if (Cell == TEXT("Oblivion.esm:0308D3")) SpawnSourcedPlacedActor(Cell);
    // Enter representative paired cells at the other held-out portal's authored XTEL.
    FString Incoming;
    if (Cell==TEXT("Oblivion.esm:035DB0")) Incoming=TEXT("Oblivion.esm:035DB6");
    else if (Cell==TEXT("Oblivion.esm:0308D3")) Incoming=TEXT("Oblivion.esm:00967D");
    else if (Cell==TEXT("Oblivion.esm:003AAF")) Incoming=TEXT("Oblivion.esm:00517B");
    else if (Cell==TEXT("Oblivion.esm:0302ED")) Incoming=TEXT("Oblivion.esm:00505C");
    else if (Cell==TEXT("Oblivion.esm:00C1F3")) Incoming=TEXT("Oblivion.esm:0355F0");
    else if (Cell==TEXT("Oblivion.esm:029571")) Incoming=TEXT("Oblivion.esm:024092");
    else if (Cell==TEXT("Oblivion.esm:012317")) Incoming=TEXT("Oblivion.esm:0451D4");
    else if (Cell==TEXT("Oblivion.esm:02C170")) Incoming=TEXT("Oblivion.esm:02C3DB");
    else if (Cell==TEXT("Oblivion.esm:01BD20")) Incoming=TEXT("Oblivion.esm:02C23A");
    else if (bWaterfront)
    {
        float StartX=0.f,StartY=250.f,StartZ=356.f,StartYaw=-90.f;
        FParse::Value(FCommandLine::Get(),TEXT("ParityWaterfrontStartX="),StartX);
        FParse::Value(FCommandLine::Get(),TEXT("ParityWaterfrontStartY="),StartY);
        FParse::Value(FCommandLine::Get(),TEXT("ParityWaterfrontStartZ="),StartZ);
        FParse::Value(FCommandLine::Get(),TEXT("ParityWaterfrontStartYaw="),StartYaw);
        return FTransform(FRotator(0,StartYaw,0),FVector(StartX,StartY,StartZ));
    }
    FParityPortal P; if (!Incoming.IsEmpty() && FParityAtlas::FindPortal(Incoming,P)) return FTransform(P.ArrivalRotation,P.Arrival-Origin+FVector(0,0,90));
    return FTransform(FRotator(0,90,0),FVector(0,-200,90));
}

bool AParityWorld::PrepareSourcedPlacedActor(const FString& Cell)
{
    if (SourcedActorFailureModeForScenario == 2 || !GetWorld()) return false;
    FString RefKey, BaseKey, CellKey;
    FTransform SourceTransformUE; float InitialHealth = 0.f;
    if (!ReadUlfgarSourceDefinition(Cell, RefKey, BaseKey, CellKey, SourceTransformUE, InitialHealth)) return false;
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AParityPlacedActor* Actor = GetWorld()->SpawnActor<AParityPlacedActor>(AParityPlacedActor::StaticClass(), SourceTransformUE, Params);
    if (!Actor) return false;
    Actor->ConfigureSourcedIdentity(RefKey, BaseKey, CellKey, SourceTransformUE, InitialHealth);
    Actor->SetActorHiddenInGame(true);

    const UParityState* State = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
    if (State)
    {
        const FParityNPC* Saved = State->GetSnapshot().NPCs.FindByPredicate([&](const FParityNPC& NPC) { return NPC.RefKey == RefKey; });
        if (Saved && !Actor->ApplyPersistenceRecord(*Saved))
        {
            SourcedActors.Remove(Actor);
            Actor->Destroy();
            return false;
        }
    }
    PendingSourcedActor = Actor;
    return true;
}

bool AParityWorld::SpawnSourcedPlacedActor(const FString& Cell)
{
    if (!PendingSourcedActor || PendingSourcedActor->IsActorBeingDestroyed() ||
        PendingSourcedActor->RefKey != TEXT("Oblivion.esm:00BC82") || PendingSourcedActor->SourceCellKey != Cell) return false;
    PendingSourcedActor->SetActorHiddenInGame(false);
    SourcedActors.Add(PendingSourcedActor);
    PendingSourcedActor = nullptr;
    return true;
}
bool AParityWorld::TraceTarget(FVector Start,FVector End,FParityTarget& Out) const
{
    const FVector Ray=End-Start;
    const double Length=Ray.Size();
    if(Length<KINDA_SMALL_NUMBER) return false;
    const FVector Direction=Ray/Length;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ParityAim));
    if(const APlayerController* PC=GetWorld()->GetFirstPlayerController()) Query.AddIgnoredActor(PC->GetPawn());
    FHitResult Wall;
    const bool bHitWall=GetWorld()->LineTraceSingleByChannel(Wall,Start,End,ECC_Visibility,Query);
    double Best=bHitWall ? Wall.Distance : Length;
    bool bFound=false;
    for (const FParityTarget& T : Targets)
    {
        const FVector ToCenter=T.Location-Start;
        const double Along=FVector::DotProduct(ToCenter,Direction);
        const double Discriminant=FMath::Square(double(T.Radius))-FMath::Max(0.,ToCenter.SizeSquared()-Along*Along);
        if(Discriminant<0.) continue;
        const double Half=FMath::Sqrt(Discriminant);
        if(Along+Half<0.) continue;
        const double Entry=FMath::Max(0.,Along-Half);
        if(Entry<=Best) { Best=Entry; Out=T; bFound=true; }
    }
    return bFound;
}
bool AParityWorld::ActivateSourcedTalk(const FParityTarget& Target)
{
    const FParityTarget* Actual = Targets.FindByPredicate([&](const FParityTarget& T) { return T.RefKey == Target.RefKey; });
    if (!Actual || Actual->Action != TEXT("Talk") || Actual->RefKey != Target.RefKey || Actual->BaseKey != Target.BaseKey) return false;
    FString Cell = CurrentCellKey;
    if (Cell.StartsWith(TEXT("Atlas:"))) Cell.RightChopInline(6);
    if (Cell == TEXT("Oblivion.esm:0308D3") && Target.RefKey == TEXT("Oblivion.esm:00BC82") && Target.BaseKey == TEXT("Oblivion.esm:00A27B"))
    {
        const AParityPlacedActor* Actor = FindPlacedActor(Target.RefKey);
        return Actor && Actor->BaseKey == Target.BaseKey && Actor->SourceCellKey == Cell &&
            Actor->bPersistenceBound && !Actor->bDiagnosticDead && Actor->PersistedHealth > 0.f;
    }
    if (Cell == TEXT("Oblivion.esm:012317") && Target.RefKey == TEXT("Oblivion.esm:01586E") && Target.BaseKey == TEXT("Oblivion.esm:01559E"))
    {
        FString Ref, Base, Name; FVector Position;
        if (!ReadMuseumUnaSourceDefinition(Ref, Base, Name, Position) || Actual->DisplayName != Name) return false;
        UParityState* State = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
        if (!State) return false;
        if (IsSavedPlacedActorDead(State, Ref)) return false;
        const FParitySnapshot& Snapshot = State->GetSnapshot();
        // The winning greeting INFO is gated by Una's identity and the museum cell.
        // A completed SE38 can retain its harmless greeting but cannot be reopened.
        if (Snapshot.bSE38Complete || Snapshot.SE38Stage >= 200) return true;
        return State->IsSE38StageDone(10) || State->RequestSE38Stage(10);
    }
    return false;
}

bool AParityWorld::ActivateTarget(const FParityTarget& Target,FTransform& OutArrival)
{
    const FParityTarget* Actual=Targets.FindByPredicate([&](const FParityTarget& T){return T.RefKey==Target.RefKey;});
    if (!Actual) return false;
    if (Actual->Action==TEXT("MuseumTalk") || Actual->Action==TEXT("MuseumDeath")) return ActivateMuseumTarget(*Actual);
    if (Actual->Action==TEXT("Door"))
    {
        FString Dest=Actual->DestinationCell; FParityPortal Portal;
        const bool bAtlas=Dest.StartsWith(TEXT("Atlas:")) && FParityAtlas::FindPortal(Actual->RefKey,Portal);
        if (!CanLoadCell(Dest)) return false;
        OutArrival=LoadCell(Dest);
        if (!WasLastCellLoadSuccessful()) return false;
        if (bAtlas) OutArrival=FTransform(Portal.ArrivalRotation,Portal.Arrival-FParityAtlas::CellOrigin(Portal.DestinationCellKey)+FVector(0,0,90));
        return true;
    }
    if (Actual->Action==TEXT("Take"))
    {
        UParityState* S=GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr; if (!S) return false;
        FParityItem Item; Item.RefKey=Actual->RefKey; Item.BaseKey=Actual->BaseKey; Item.OwnerKey=Actual->OwnerKey; Item.DisplayName=Actual->DisplayName;
        if (!S->AddItem(Item)) return false;
        // Rebuild to remove the selected proxy and retain all other placed references.
        LoadCell(CurrentCellKey); return WasLastCellLoadSuccessful();
    }
    return false;
}
