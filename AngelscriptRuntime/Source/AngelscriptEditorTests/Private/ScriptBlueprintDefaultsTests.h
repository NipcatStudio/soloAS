// SPDX-License-Identifier: MIT
#pragma once

#include "CoreMinimal.h"
#include "ScriptBlueprintDefaultsTests.generated.h"

USTRUCT()
struct FSoloASInlinePayload
{
    GENERATED_BODY()

    UPROPERTY(Instanced)
    TObjectPtr<UObject> Child;

    UPROPERTY()
    FString Label;
};
