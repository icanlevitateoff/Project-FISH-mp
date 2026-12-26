#pragma once

// The precompiled header: what nearly every source file includes, read once instead of once per file. The project puts it in front of
// every file by itself (ForcedIncludeFiles), so nothing has to include it. Keep out what changes often: a change here rebuilds everything.

#include "reboot.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iostream>
#include <list>
#include <locale>
#include <map>
#include <numeric>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
