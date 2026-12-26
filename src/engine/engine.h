#ifndef HOI_ENGINE_H
#define HOI_ENGINE_H

#include "db/db.h"
#include <stddef.h>

int engine_issue_move_order(HoIDB *db,
                            int nation_id,
                            const int *unit_ids,
                            int unit_count,
                            int target_province_id,
                            char *out_msg,
                            size_t msg_sz);

int engine_step_day(HoIDB *db);

#endif
