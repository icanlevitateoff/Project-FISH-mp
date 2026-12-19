#include "GameState.h"

#include "GameplayStatics.h"

#include "reboot.h"

float AGameState::GetServerWorldTimeSeconds()
{
	UWorld* World = GetWorld();
	if (World)
	{
		static auto ServerWorldTimeSecondsDeltaOffset = this->GetOffset("ServerWorldTimeSecondsDelta");
		if (Engine_Version >= 500) // double in UE5
			return UGameplayStatics::GetTimeSeconds(World) + (float)Get<double>(ServerWorldTimeSecondsDeltaOffset);

		return UGameplayStatics::GetTimeSeconds(World) + Get<float>(ServerWorldTimeSecondsDeltaOffset);
	}

	return 0.f;
}