/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

/* What became of one request to put a PC to sleep (Vibepollo's power actions). */
typedef enum host_sleep_result
{
    HOST_SLEEP_ACCEPTED = 0,  /* the PC took the request; it is not asleep yet */
    HOST_SLEEP_UNANSWERED,    /* the request was sent, the answer was lost: it may go to sleep */
    HOST_SLEEP_NOT_ALLOWED,   /* the PC's owner has not allowed it for this console */
    HOST_SLEEP_NOT_SUPPORTED, /* the PC cannot sleep, or its host has no such request */
    HOST_SLEEP_BUSY,          /* an app or a stream, also another device's */
    HOST_SLEEP_QUIT_FAILED,   /* the app the player chose to quit is still there */
    HOST_SLEEP_FAILED         /* the PC was not reached, or refused for another reason */
} host_sleep_result_t;
