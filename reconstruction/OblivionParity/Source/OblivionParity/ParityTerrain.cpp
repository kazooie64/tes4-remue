#include "ParityTerrain.h"
#include "ProceduralMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace { constexpr double TESUnitInCentimeters = 1.42875; constexpr int32 Side = 33; constexpr int32 RecordSize = 1101; }
AParityTerrain::AParityTerrain()
{
    PrimaryActorTick.bCanEverTick=true;
    Mesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("LegacyLandscape")); RootComponent=Mesh;
    Mesh->bUseComplexAsSimpleCollision=true;
    Mesh->SetCollisionProfileName(TEXT("BlockAll"));
}
int64 AParityTerrain::Key(int32 X,int32 Y) { return int64((uint64(uint32(X))<<32)|uint32(Y)); }
bool AParityTerrain::InitializeTerrain(const FVector& InOriginTES)
{
    TArray<uint8> Bytes;
    if(!FFileHelper::LoadFileToArray(Bytes,*(FPaths::ProjectContentDir()/TEXT("ParityData/tamriel-land.ptl"))) ||
       Bytes.Num()<8 || FMemory::Memcmp(Bytes.GetData(),"PTL1",4)!=0) return false;
    uint32 Count=0; FMemory::Memcpy(&Count,Bytes.GetData()+4,4);
    if(Count==0 || Count>100000 || uint64(Bytes.Num())!=8ull+uint64(Count)*RecordSize) return false;
    TMap<int64,FParityTerrainTile> Loaded; Loaded.Reserve(Count);
    const uint8* P=Bytes.GetData()+8;
    for(uint32 I=0;I<Count;++I,P+=RecordSize)
    {
        int32 X,Y; float RowBase; FMemory::Memcpy(&X,P,4); FMemory::Memcpy(&Y,P+4,4); FMemory::Memcpy(&RowBase,P+8,4);
        if(!FMath::IsFinite(RowBase) || Loaded.Contains(Key(X,Y))) return false;
        FParityTerrainTile Tile;
        for(int32 Row=0;Row<Side;++Row)
        {
            RowBase += int8(P[12+Row*Side]); float V=RowBase;
            for(int32 Col=0;Col<Side;++Col) { if(Col) V+=int8(P[12+Row*Side+Col]); Tile.Heights[Row*Side+Col]=V*8.f; }
        }
        Loaded.Add(Key(X,Y),MoveTemp(Tile));
    }
    Tiles=MoveTemp(Loaded); OriginTES=InOriginTES; CurrentX=MAX_int32; CurrentY=MAX_int32;
    StreamAround(FMath::FloorToInt(OriginTES.X/4096.0),FMath::FloorToInt(OriginTES.Y/4096.0));
    return true;
}
bool AParityTerrain::SampleHeight(int32 CellX,int32 CellY,int32 X,int32 Y,float& OutTES) const
{
    const FParityTerrainTile* Tile=Tiles.Find(Key(CellX,CellY));
    if(!Tile || X<0 || X>=Side || Y<0 || Y>=Side) return false;
    OutTES=Tile->Heights[Y*Side+X]; return true;
}
FVector AParityTerrain::TESPositionToWorld(const FVector& PositionTES) const
{
    const FVector Local((PositionTES.X-OriginTES.X)*TESUnitInCentimeters,
                        -(PositionTES.Y-OriginTES.Y)*TESUnitInCentimeters,
                        (PositionTES.Z-OriginTES.Z)*TESUnitInCentimeters);
    return GetActorTransform().TransformPosition(Local);
}
bool AParityTerrain::WorldPositionToTES(const FVector& PositionWorld,FVector& OutTES) const
{
    const FVector Local=GetActorTransform().InverseTransformPosition(PositionWorld);
    OutTES=FVector(OriginTES.X+Local.X/TESUnitInCentimeters,
                   OriginTES.Y-Local.Y/TESUnitInCentimeters,
                   OriginTES.Z+Local.Z/TESUnitInCentimeters);
    return FMath::IsFinite(OutTES.X) && FMath::IsFinite(OutTES.Y) && FMath::IsFinite(OutTES.Z);
}
bool AParityTerrain::HasGrid(int32 CellX,int32 CellY) const
{
    return Tiles.Contains(Key(CellX,CellY));
}
bool AParityTerrain::WorldPositionToGrid(const FVector& PositionWorld,FIntPoint& OutGrid) const
{
    FVector TES;
    if (!WorldPositionToTES(PositionWorld,TES)) return false;
    OutGrid=FIntPoint(FMath::FloorToInt(TES.X/4096.0),FMath::FloorToInt(TES.Y/4096.0));
    return HasGrid(OutGrid.X,OutGrid.Y);
}
void AParityTerrain::StreamAroundWorldPosition(const FVector& PositionWorld)
{
    FVector TES;
    if (!WorldPositionToTES(PositionWorld,TES)) return;
    StreamAround(FMath::FloorToInt(TES.X/4096.0),FMath::FloorToInt(TES.Y/4096.0));
}
void AParityTerrain::StreamAround(int32 CellX,int32 CellY)
{
    if(CellX==CurrentX && CellY==CurrentY) return;
    CurrentX=CellX; CurrentY=CellY; Mesh->ClearAllMeshSections(); int32 Section=0;
    for(int32 DY=-1;DY<=1;++DY) for(int32 DX=-1;DX<=1;++DX)
    {
        const int32 X=CellX+DX,Y=CellY+DY; const FParityTerrainTile* Tile=Tiles.Find(Key(X,Y)); if(!Tile) continue;
        TArray<FVector> V, Normals; TArray<int32> Indices; V.Reserve(1089); Normals.Reserve(1089); Indices.Reserve(6144);
        for(int32 R=0;R<Side;++R) for(int32 C=0;C<Side;++C) {
            V.Emplace((X*4096.0+C*128.0-OriginTES.X)*TESUnitInCentimeters,-(Y*4096.0+R*128.0-OriginTES.Y)*TESUnitInCentimeters,(Tile->Heights[R*Side+C]-OriginTES.Z)*TESUnitInCentimeters);
            const int32 L=FMath::Max(0,C-1), Right=FMath::Min(Side-1,C+1);
            const int32 Up=FMath::Max(0,R-1), Down=FMath::Min(Side-1,R+1);
            const double ColumnSlope=(Tile->Heights[R*Side+Right]-Tile->Heights[R*Side+L])/((Right-L)*128.);
            const double RowSlope=(Tile->Heights[Down*Side+C]-Tile->Heights[Up*Side+C])/((Down-Up)*128.);
            Normals.Add(FVector(-ColumnSlope,RowSlope,1.).GetSafeNormal());
        }
        for(int32 R=0;R<32;++R) for(int32 C=0;C<32;++C)
        {
            const int32 A=R*Side+C,B=A+1,D=A+Side,E=D+1;
            Indices.Append({A,B,D,B,E,D});
        }
        Mesh->CreateMeshSection(Section++,V,Indices,Normals,TArray<FVector2D>(),TArray<FColor>(),TArray<FProcMeshTangent>(),true);
    }
    ActiveCount=Section;
}
void AParityTerrain::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds); if(Tiles.IsEmpty()) return;
    const APlayerController* PC=GetWorld()->GetFirstPlayerController(); const APawn* Pawn=PC ? PC->GetPawn() : nullptr; if(!Pawn) return;
    StreamAroundWorldPosition(Pawn->GetActorLocation());
}
