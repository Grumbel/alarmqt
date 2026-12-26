// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "Alarm.h"

#include <QString>

#include <optional>

/** User-facing lifecycle of an alarm. */
enum class AlarmState { Active, Disabled, Done };

AlarmState alarmState(const Alarm& a);

/**
 * What the user entered in the Edit alarm dialog.
 *
 * `expression` is the same syntax as the main input line; it is the single
 * source of the alarm time (there is no separate date/time field).
 * `state` applies only when the expression is unchanged. A new expression
 * arms the alarm itself (or pauses it, when it starts with `disabled`).
 */
struct AlarmEdit {
    QString expression;
    QString label;
    AlarmState state = AlarmState::Active;
    std::optional<NotificationStyle> style;

    /**
     * Move leading modifiers (`silent`, `disabled`, ...) and a trailing note
     * out of `expression` into `style` / `state` / `label`, leaving only the
     * time part. Returns false (and changes nothing) if it does not parse.
     *
     * When `rearm` is true, `state` becomes Active unless the expression
     * itself pauses the alarm (`disabled` / `paused`). Otherwise `state` is
     * kept, and only raised to Disabled when the expression says so.
     */
    bool normalize(bool rearm = false);
};

struct AlarmEditOutcome {
    std::optional<Alarm> alarm; ///< nullopt on error
    QString error;              ///< user-facing reason when alarm is nullopt
    bool rescheduled = false;   ///< time was (re)computed from the expression
};

/**
 * Apply an edit to `base` (the alarm's current state).
 *
 * A changed expression is a new schedule and arms the alarm: it is never
 * left DONE, and it is paused only when the expression starts with
 * `disabled` / `paused`. `edit.state` is ignored in that case.
 *
 * An unchanged expression keeps the schedule, including a pending snooze.
 * `edit.state` then still applies, and reopening a DONE alarm re-evaluates
 * the expression like Restart.
 */
AlarmEditOutcome applyAlarmEdit(const Alarm& base, const QString& originalCommand,
                                AlarmEdit edit);
