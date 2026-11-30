#pragma once
class AActor;
// Reads existing component body setups only; never cooks or mutates collision.
void ParityExportCollisionIfRequested(AActor* Actor);
