#include "ParityCensus.h"
#include "ParityGame.h"
#include "ParityState.h"
#include "ProceduralMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstance.h"
#include "Engine/Texture.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"

namespace
{
using JObject=TSharedRef<FJsonObject>;
using JValues=TArray<TSharedPtr<FJsonValue>>;
TSharedPtr<FJsonObject> Read(const FString& File)
{
    FString Text; TSharedPtr<FJsonObject> Result;
    if (FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas")/File)))
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Result);
    return Result;
}
FString Sha(const TArray<uint8>& Bytes)
{
    uint8 Hash[20]; FSHA1::HashBuffer(Bytes.GetData(),Bytes.Num(),Hash); return BytesToHex(Hash,20).ToLower();
}
void Append(TArray<uint8>& Bytes,const void* Data,int32 Size)
{
    Bytes.Append(static_cast<const uint8*>(Data),Size);
}
UProceduralMeshComponent* FindMesh(const TArray<UProceduralMeshComponent*>& Meshes,const FString& File)
{
    const FName Tag(*(TEXT("SourceFile:")+File));
    for (UProceduralMeshComponent* Mesh:Meshes) if (Mesh && Mesh->ComponentHasTag(Tag)) return Mesh;
    return nullptr;
}
JObject DescribeSection(UProceduralMeshComponent& Mesh,int32 Slot,const FString& File)
{
    JObject O=MakeShared<FJsonObject>(); O->SetStringField(TEXT("file"),File); O->SetNumberField(TEXT("section"),Slot);
    O->SetStringField(TEXT("component"),Mesh.GetName()); O->SetBoolField(TEXT("registered"),Mesh.IsRegistered());
    O->SetBoolField(TEXT("component_visible"),Mesh.IsVisible() && !Mesh.bHiddenInGame);
    const FProcMeshSection* S=Mesh.GetProcMeshSection(Slot);
    O->SetBoolField(TEXT("exists"),S!=nullptr);
    if (!S) return O;
    O->SetBoolField(TEXT("section_visible"),S->bSectionVisible); O->SetBoolField(TEXT("collision_enabled"),S->bEnableCollision);
    O->SetNumberField(TEXT("vertices"),S->ProcVertexBuffer.Num()); O->SetNumberField(TEXT("indices"),S->ProcIndexBuffer.Num());
    TArray<uint8> V,I; V.Reserve(S->ProcVertexBuffer.Num()*32); I.Reserve(S->ProcIndexBuffer.Num()*4);
    for (const FProcMeshVertex& P:S->ProcVertexBuffer)
    {
        float Values[8]={(float)P.Position.X,(float)P.Position.Y,(float)P.Position.Z,(float)P.Normal.X,(float)P.Normal.Y,(float)P.Normal.Z,(float)P.UV0.X,(float)P.UV0.Y};
        Append(V,Values,sizeof(Values));
    }
    for (uint32 Index:S->ProcIndexBuffer) Append(I,&Index,sizeof(Index));
    O->SetStringField(TEXT("vertex_sha1"),Sha(V)); O->SetStringField(TEXT("index_sha1"),Sha(I));
    UMaterialInterface* Material=Mesh.GetMaterial(Slot); O->SetStringField(TEXT("material"),Material?Material->GetPathName():TEXT(""));
    UTexture* Texture=nullptr;
    if (Material) Material->GetTextureParameterValue(FMaterialParameterInfo(TEXT("DiffuseMap")),Texture);
    O->SetStringField(TEXT("diffuse_texture"),Texture?Texture->GetPathName():TEXT(""));
    return O;
}
bool Submitted(UProceduralMeshComponent* Mesh,const TArray<TSharedPtr<FJsonValue>>& Segments)
{
    if (!Mesh || !Mesh->IsRegistered() || !Mesh->IsVisible() || Mesh->bHiddenInGame || Segments.IsEmpty()) return false;
    for (const auto& V:Segments)
    {
        auto Segment=V->AsObject(); if (!Segment) return false;
        const int32 Slot=Segment->GetIntegerField(TEXT("section")); const FProcMeshSection* S=Mesh->GetProcMeshSection(Slot);
        const int32 First=Segment->GetIntegerField(TEXT("index_start")), Count=Segment->GetIntegerField(TEXT("index_count"));
        const int32 Vertex=Segment->GetIntegerField(TEXT("vertex_start")), Vertices=Segment->GetIntegerField(TEXT("vertex_count"));
        if (!S || !S->bSectionVisible || First<0 || Count<=0 || First+Count>S->ProcIndexBuffer.Num() || Vertex<0 || Vertices<=0 || Vertex+Vertices>S->ProcVertexBuffer.Num()) return false;
    }
    return true;
}
}
void RunParityCensus(AParityPlayer& Player,const FString& ReportFile)
{
    JObject Report=MakeShared<FJsonObject>(); Report->SetNumberField(TEXT("schema"),1);
    Report->SetStringField(TEXT("meaning"),TEXT("Submitted visible mesh sections; no camera occlusion or on-screen visibility claim."));
    auto Coverage=Read(TEXT("placement-coverage.json")); auto Index=Read(TEXT("mesh-index.json")); auto ItemData=Read(TEXT("placed-items.json"));
    JValues Cells; bool bInputs=Coverage.IsValid() && Index.IsValid() && ItemData.IsValid();
    if (bInputs) for (const auto& CV:Coverage->GetArrayField(TEXT("cells")))
    {
        auto C=CV->AsObject(); if (!C) continue; const FString Cell=C->GetStringField(TEXT("cell"));
        JObject Out=MakeShared<FJsonObject>(); Out->SetStringField(TEXT("cell"),Cell);
        const bool bTravel=Player.Travel(TEXT("Atlas:")+Cell); Out->SetBoolField(TEXT("travel_success"),bTravel);
        Out->SetStringField(TEXT("current_cell"),Player.Scene?Player.Scene->CurrentCellKey:TEXT(""));
        FString MainFile;
        for (const auto& IV:Index->GetArrayField(TEXT("entries"))) { auto O=IV->AsObject(); if (O && O->GetStringField(TEXT("cell"))==Cell) MainFile=O->GetStringField(TEXT("file")); }
        TArray<UProceduralMeshComponent*> Meshes; if (Player.Scene) Player.Scene->GetComponents(Meshes);
        TArray<UStaticMeshComponent*> StaticMeshes; if (Player.Scene) Player.Scene->GetComponents(StaticMeshes);
        TMap<FString,TSharedPtr<FJsonObject>> Records; TMap<FString,FString> SourceFiles;
        auto AddReceipt=[&](const FString& File)
        {
            if (!File.EndsWith(TEXT(".bin"))) return;
            auto Receipt=Read(File.LeftChop(4)+TEXT(".json")); if (!Receipt) return;
            for (const auto& V:Receipt->GetArrayField(TEXT("placements"))) { auto R=V->AsObject(); if (R) { const FString Ref=R->GetStringField(TEXT("ref"));Records.Add(Ref,R);SourceFiles.Add(Ref,File); } }
        };
        AddReceipt(MainFile);
        for (const auto& V:ItemData->GetArrayField(TEXT("cells")))
        {
            auto O=V->AsObject(); if (!O || O->GetStringField(TEXT("cell"))!=Cell) continue;
            for (const auto& VItem:O->GetArrayField(TEXT("items"))) { auto Item=VItem->AsObject(); if (Item) AddReceipt(Item->GetStringField(TEXT("mesh"))); }
        }
        JValues Sections;
        for (UProceduralMeshComponent* Mesh:Meshes)
        {
            if (!Mesh || (!Mesh->ComponentHasTag(TEXT("ArchivedGeometry")) && !Mesh->ComponentHasTag(TEXT("ArchivedItem")))) continue;
            FString File;
            for (const FName& Tag:Mesh->ComponentTags) { const FString S=Tag.ToString(); if (S.StartsWith(TEXT("SourceFile:"))) File=S.Mid(11); }
            for (int32 Slot=0;Slot<3;++Slot) if (Mesh->GetProcMeshSection(Slot)) Sections.Add(MakeShared<FJsonValueObject>(DescribeSection(*Mesh,Slot,File)));
        }
        JValues Refs; TMap<FString,int32> Counts;
        for (const auto& RV:C->GetArrayField(TEXT("refs")))
        {
            auto Source=RV->AsObject(); if (!Source) continue; JObject R=MakeShared<FJsonObject>();
            const FString Ref=Source->GetStringField(TEXT("ref")); const FString Status=Source->GetStringField(TEXT("status"));
            R->SetStringField(TEXT("ref"),Ref); R->SetStringField(TEXT("base"),Source->GetStringField(TEXT("base"))); R->SetStringField(TEXT("source_status"),Status);
            const FString File=SourceFiles.FindRef(Ref); auto Rec=Records.FindRef(Ref); UProceduralMeshComponent* Mesh=File.IsEmpty()?nullptr:FindMesh(Meshes,File);
            bool bSubmitted=false;
            if (Rec) {
                const auto& Seg=Rec->GetArrayField(TEXT("segments")); R->SetArrayField(TEXT("segments"),Seg);
                R->SetObjectField(TEXT("placement"),Rec->GetObjectField(TEXT("placement")));
                R->SetStringField(TEXT("nif_sha256"),Rec->GetStringField(TEXT("nif_sha256")));
                R->SetStringField(TEXT("glb_sha256"),Rec->GetStringField(TEXT("glb_sha256")));
                bSubmitted=Submitted(Mesh,Seg);
            }
            R->SetStringField(TEXT("file"),File); R->SetBoolField(TEXT("submitted"),bSubmitted);
            bool bProxy=false; const FName ProxyTag(*(TEXT("TargetRef:")+Ref));
            for (UStaticMeshComponent* Static:StaticMeshes) if (Static && Static->ComponentHasTag(ProxyTag) && Static->IsRegistered() && Static->IsVisible() && !Static->bHiddenInGame) bProxy=true;
            R->SetBoolField(TEXT("visible_proxy_component"),bProxy);
            const FString RuntimeStatus=bSubmitted?TEXT("submitted_geometry"):bProxy?TEXT("visible_proxy_component"):Rec?TEXT("source_mesh_missing_or_hidden"):TEXT("omitted_or_nonvisual");
            R->SetStringField(TEXT("runtime_status"),RuntimeStatus); ++Counts.FindOrAdd(RuntimeStatus);
            Refs.Add(MakeShared<FJsonValueObject>(R));
        }
        JObject CountObject=MakeShared<FJsonObject>(); for (const auto& Pair:Counts) CountObject->SetNumberField(Pair.Key,Pair.Value);
        Out->SetObjectField(TEXT("counts"),CountObject); Out->SetArrayField(TEXT("sections"),Sections); Out->SetArrayField(TEXT("refs"),Refs); Cells.Add(MakeShared<FJsonValueObject>(Out));
    }
    Report->SetBoolField(TEXT("inputs_loaded"),bInputs); Report->SetArrayField(TEXT("cells"),Cells);
    FString Json; FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
    const bool bSaved=FFileHelper::SaveStringToFile(Json,*ReportFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    FPlatformMisc::RequestExitWithStatus(false,bSaved?0:3);
}
