#pragma once

#include <main.h>
#include <cstdint>
#include <string>

namespace gta6 {

// Async GTA VI 1.0.2.1 spawner & inventory item giver running on the ViceHook script fiber.
// Uses ViceHook's spawnVehicle first, falling back to TLS-slot discovery (matching build 1794606036)
// when ViceHook's fixed TLS slot differs. Also wraps VI_GIVE_ITEM_TO_PED_ASYNC for story weapons.
namespace spawner {

bool SpawnVehicle(uint64_t modelKey, Vector3 pos, float heading, Vehicle* out, std::string* errOut = nullptr);
bool GiveWeaponItem(const Ped& ped, uint32_t weaponHash, std::string* errOut = nullptr);

} // namespace spawner

} // namespace gta6
