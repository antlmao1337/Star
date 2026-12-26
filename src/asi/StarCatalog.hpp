#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gta6 {

uint32_t JoaatHash(std::string_view text) noexcept;

// Low 64 bits of MurmurHash3_x64_128(lowercase(name), seed 0).
// Verified against GTA VI 1.0.2.1 vehicle model keys and "player_story000_00" == 0x6B13B6B43F959856.
uint64_t MurmurModelKey(std::string_view name) noexcept;

struct VehicleEntry {
    std::string category;
    std::string modelName;
    std::string displayName;
    uint64_t modelKey = 0;
};

struct VehicleCategory {
    std::string name;
    std::vector<VehicleEntry> vehicles;
};

struct VehicleCatalog {
    std::vector<VehicleCategory> categories;
    size_t totalVehicles = 0;
};

struct WeaponEntry {
    uint32_t hash = 0;
    std::string name;
    std::string category;
};

struct WeaponCategory {
    std::string name;
    std::vector<WeaponEntry> weapons;
};

struct WeaponCatalog {
    std::vector<WeaponCategory> categories;
    size_t totalWeapons = 0;
};

struct EquipmentEntry {
    uint32_t hash = 0;
    std::string name;
    std::string category;
};

struct EquipmentCategory {
    std::string name;
    std::vector<EquipmentEntry> items;
};

struct EquipmentCatalog {
    std::vector<EquipmentCategory> categories;
    size_t totalItems = 0;
};

VehicleCatalog ParseVehiclesCatalog(std::string_view text);
VehicleCatalog LoadVehiclesCatalogFile(const std::wstring& filePath);

std::vector<WeaponEntry> ParseWeaponsCatalog(std::string_view text);
std::vector<WeaponEntry> LoadWeaponsCatalogFile(const std::wstring& filePath);
WeaponCatalog BuildWeaponCategories(const std::vector<WeaponEntry>& weapons);

EquipmentCatalog ParseEquipmentCatalog(std::string_view text);
EquipmentCatalog LoadEquipmentCatalogFile(const std::wstring& filePath);

} // namespace gta6
