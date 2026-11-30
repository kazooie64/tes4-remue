#pragma once

#include "CoreMinimal.h"

class AParityPlayer;

// Explicit synthetic rule controls; never entered by ordinary gameplay.
void RunParityPawnSlideControls(AParityPlayer& Player,const FString& ReportPath);
