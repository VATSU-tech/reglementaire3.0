#pragma once

#include "../schedule/schedule.h"

namespace Storage {
bool begin();
bool load(Schedule::Snapshot& snapshot);
bool save(const Schedule::Snapshot& snapshot);
}  // namespace Storage
