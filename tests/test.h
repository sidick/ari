/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef ARI_TEST_H
#define ARI_TEST_H

/* Minimal test support: CHECK() records a failure and carries on; main()
 * returns TEST_RESULT(). */

#include <stdio.h>

static int test_failures;

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            test_failures++; \
        } \
    } while (0)

#define TEST_RESULT() (test_failures ? 1 : 0)

#endif
