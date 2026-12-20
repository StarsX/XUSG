#pragma once

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#ifndef XUSG_INTERFACE
#define XUSG_INTERFACE __attribute__((visibility("default")))
#endif

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cassert>
#include <string>
#include <vector>
#include <memory>
#include <algorithm>
#include <functional>
#include <unordered_map>
#include <map>
#include <mutex>
#include <iostream>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <type_traits>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <cfloat>
#include <dxgiformat.h>
#include <DirectXMath.h>
#include <DirectXPackedVector.h>

#ifndef MAX_PATH
#define MAX_PATH 260
#endif

#define __declspec(x)
