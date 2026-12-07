#include "ProbeActors.h"

void AProbeTarget::ApplyEffect() {}
void AProbeOther::ApplyEffect() {}

void InvokeProbe(AProbeTarget& Target)
{
	Target.ApplyEffect();
}
