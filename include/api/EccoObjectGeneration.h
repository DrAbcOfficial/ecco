#pragma once
#include <cstdint>

class IPlayerStorageItem;
class IEccoBaseExcutor;

using EccoPlayerStorageGeneration = std::uint64_t (*)(const IPlayerStorageItem*);
using EccoMenuGeneration          = std::uint64_t (*)(const IEccoBaseExcutor*);
using EccoSetObjectGenerations    = void (*)(EccoPlayerStorageGeneration, EccoMenuGeneration);
