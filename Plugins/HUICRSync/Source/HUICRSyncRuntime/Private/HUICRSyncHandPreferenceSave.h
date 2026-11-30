#pragma once

#include "GameFramework/SaveGame.h"
#include "HUICRSyncTypes.h"
#include "HUICRSyncHandPreferenceSave.generated.h"

UCLASS()
class UHUICRSyncHandPreferenceSave : public USaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY(SaveGame)
	EHUICRHand PreferredHand = EHUICRHand::Right;
};
