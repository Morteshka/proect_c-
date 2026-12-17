#pragma once

#include "Commandlets/Commandlet.h"
#include "TWContentCommandlet.generated.h"

UCLASS()
class UTWContentCommandlet : public UCommandlet
{
	GENERATED_BODY()
public:
	virtual int32 Main(const FString& Params) override;
};
