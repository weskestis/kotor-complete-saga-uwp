#pragma once
#include <filesystem>
#include <string>
#include <vector>
namespace k1 {
std::vector<std::string> pack_names();
// Destination must be new. Never extract over an existing game or save.
void unpack_pc(const std::filesystem::path& file,const std::filesystem::path& destination);
}
