#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "ParityWorld.h"
#include "ParityGame.generated.h"

class UCameraComponent;
class UTexture2D;
class UFontFace;
class UFont;
class UParityState;
enum class EParityPage { Play, Menu, Save, Load, Journal, Travel, Atlas, LevelUp, Skills, Book, Conversation, Training, LoadConfirm, Title, TitleLoad, TitleLoadConfirm };

UCLASS()
class AParityPlayer : public ACharacter
{
    GENERATED_BODY()
public:
    AParityPlayer(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
    void InitializeSession();
    bool Use();
    bool Aim(FParityTarget& Out) const;
    bool Travel(const FString& Cell);
    bool SelectSlot(int32 Number);
    bool SelectLoadConfirmationChoice(int32 Number);
    bool SelectTitleOption(int32 Number);
    bool MoveTitleOption(int32 Delta);
    bool MoveTitleSlot(int32 Delta);
    FString LoadConfirmationText() const;
    bool Confirm();
    void Cancel();
    void Choose(int32 Number);
    void OpenPage(EParityPage Next);
    void RestorePose(const FTransform& Transform);
    UParityState* State() const;
    FString Prompt() const;
    void Menu();
    void Journal();
    UPROPERTY() TObjectPtr<AParityWorld> Scene;
    EParityPage Page = EParityPage::Play;
    int32 SelectedSlot = 1, LoadedSlot = 0, LoadConfirmChoice = 0;
    int32 TitleOption = 0, TitleLoadConfirmChoice = 1;
    FString Status;
    FString OpenBookBaseKey;
    FString OpenBookSourceEditorId;
    int32 OpenBookSkillIndex = INDEX_NONE;
    FString ConversationSpeaker;
    FString LastDoorRef;
    FTransform LastDoorPose=FTransform::Identity;
    int32 SelectedAttribute = 0;
    TArray<FString> AtlasCells;
    int32 AtlasIndex=0;
protected:
    virtual void SetupPlayerInputComponent(UInputComponent* Input) override;
private:
    friend void RunParityTrainingScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile);
    friend void RunParityTrainingWorldScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile);
    UPROPERTY() TObjectPtr<UCameraComponent> Camera;
    FString ActiveTrainingRefKey;
    FString ActiveTrainingCellKey;
    void Forward(float Value);
    void Strafe(float Value);
    void Turn(float Value);
    void Look(float Value);
    void Activate();
    void One();
    void Two();
    void Three();
    void Four();
    void Five();
    void Six();
    void Seven();
    void Eight();
    void Nine();
    void Zero();
    void AddAttribute();
    void RemoveAttribute();
    void Enter();
    void StartJump();
    bool LoadSlotAndApply(int32 Slot);
    void CloseBook();
};

UCLASS()
class AParityGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    AParityGameMode();
    virtual void RestartPlayer(AController* NewPlayer) override;
    virtual void StartPlay() override;
};

UCLASS()
class AParityHUD : public AHUD
{
    GENERATED_BODY()
public:
    bool EnsureContextualItemAssetsLoaded();
    bool HasContextualFontPayloadsResident() const;
    FString GetContextualAssetDiagnostics() const;
    virtual void DrawHUD() override;
private:
    UPROPERTY(Transient) TObjectPtr<UTexture2D> ContextualCardFrame;
    UPROPERTY(Transient) TObjectPtr<UTexture2D> ContextualIconAtlas;
    UPROPERTY(Transient) TObjectPtr<UTexture2D> ContextualKeyLeft;
    UPROPERTY(Transient) TObjectPtr<UTexture2D> ContextualKeyMiddle;
    UPROPERTY(Transient) TObjectPtr<UTexture2D> ContextualKeyRight;
    UPROPERTY(Transient) TObjectPtr<UFontFace> ContextualTitleFontFace;
    UPROPERTY(Transient) TObjectPtr<UFontFace> ContextualMediumFontFace;
    UPROPERTY(Transient) TObjectPtr<UFont> ContextualTitleCanvasFont;
    UPROPERTY(Transient) TObjectPtr<UFont> ContextualMediumCanvasFont;
    bool bContextualAssetsAttempted = false;
    bool bContextualAssetsLoaded = false;
};
