// DataRoot (common/data_root.h) off Windows.
#include "common/data_root.h"
#include "linux/paths_linux.h"

std::filesystem::path DataRoot() { return linuxpaths::DataDir(); }
