#pragma once

#include "Components/TextRenderComponent.h"
#include "UObject/Interface.h"
#include "HUICRShowcaseColorPointer.generated.h"

class UIsdkControllerRigComponent;

UINTERFACE(BlueprintType)
class HUICRSYNCDEMOS_API UHUICRShowcaseColorTarget : public UInterface
{
	GENERATED_BODY()
};

class HUICRSYNCDEMOS_API IHUICRShowcaseColorTarget
{
	GENERATED_BODY()
public:
	/** The local player pointed at this example and pressed the preferred controller's face button. */
	UFUNCTION(BlueprintCallable, BlueprintImplementableEvent, Category="HUICR Sync|Showcase")
	void OnShowcaseColorRequested(FVector NewColor);
};

/** Provides one local controller hint and routes a press to the single example under the ray. */
UCLASS(ClassGroup=(HUICRSync), meta=(BlueprintSpawnableComponent))
class HUICRSYNCDEMOS_API UHUICRShowcaseColorPointer : public UTextRenderComponent
{
	GENERATED_BODY()
public:
	UHUICRShowcaseColorPointer();
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;

private:
	TWeakObjectPtr<UIsdkControllerRigComponent> LeftControllerRig;
	TWeakObjectPtr<UIsdkControllerRigComponent> RightControllerRig;
	bool bWasLeftDown = false;
	bool bWasRightDown = false;
};
