// SPDX-License-Identifier: MPL-2.0
/**
 * The trace, for the host tests: nothing is logged, but the arguments are checked.
 */
#ifndef SYS_APP_H
#define SYS_APP_H

#include <stdio.h>

#define TS_ON    1
#define VLEVEL_M 2
#define APP_LOG(TS, VL, ...) ((void)(TS), (void)(VL), (void)snprintf(NULL, 0U, __VA_ARGS__))

#endif /* SYS_APP_H */
