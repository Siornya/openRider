#include "ProbeActors.h"

void AProbeTarget::ApplyEffect /* @target-definition */ () {}
void AProbeOther::ApplyEffect() {}

void InvokeProbe(AProbeTarget& Target) {
	Target.ApplyEffect /* @target-call */ ();
}
