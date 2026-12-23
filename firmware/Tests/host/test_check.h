// SPDX-License-Identifier: MPL-2.0
/**
 * Check macro shared by the host test files.
 */
#ifndef TEST_CHECK_H
#define TEST_CHECK_H

#include <stdio.h>

extern int failures;

#define CHECK(cond)                                                   \
  do                                                                  \
  {                                                                   \
    if (!(cond))                                                      \
    {                                                                 \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      failures++;                                                     \
    }                                                                 \
  } while (0)

#endif /* TEST_CHECK_H */
