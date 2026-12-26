// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "EditAlarmDialog.h"

#include "AlarmManager.h"

#include <QCalendarWidget>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QTimeEdit>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

namespace {

QString formatLocal(const QDateTime& utc) {
    return QLocale().toString(utc.toLocalTime(), QStringLiteral("ddd yyyy-MM-dd HH:mm:ss"));
}

QString colored(const QWidget* w, const QString& escaped) {
    const bool dark = w->palette().color(QPalette::Window).lightness() < 128;
    return QStringLiteral("<span style=\"color:%1\">%2</span>")
        .arg(QLatin1String(dark ? "#ff7b72" : "#c0392b"), escaped);
}

QLabel* fieldCaption(const QString& text, QWidget* buddy) {
    auto* label = new QLabel(text);
    label->setBuddy(buddy);
    return label;
}

bool isStyleWord(const QString& w) {
    return w == QLatin1String("simple") || w == QLatin1String("normal")
        || w == QLatin1String("standard") || w == QLatin1String("max")
        || w == QLatin1String("fullscreen") || w == QLatin1String("silent")
        || w == QLatin1String("notify") || w == QLatin1String("notification")
        || w == QLatin1String("tray");
}

/** Drop leading `disabled` / `paused` words; leave style words and the time. */
QString stripLeadingPause(const QString& expr) {
    const QStringList tokens = expr.split(QRegularExpression(QStringLiteral("\\s+")),
                                          Qt::SkipEmptyParts);
    QStringList out;
    bool leading = true;
    for (const QString& t : tokens) {
        const QString w = t.toLower();
        if (leading && (w == QLatin1String("disabled") || w == QLatin1String("paused")))
            continue;
        if (leading && isStyleWord(w)) {
            out << t;
            continue;
        }
        leading = false;
        out << t;
    }
    return out.join(QLatin1Char(' '));
}

} // namespace

EditAlarmDialog::EditAlarmDialog(const Alarm& alarm, QWidget* parent)
    : QDialog(parent)
    , m_alarm(alarm) {
    if (m_alarm.label.isEmpty())
        setWindowTitle(tr("Edit alarm"));
    else
        setWindowTitle(tr("Edit alarm — %1").arg(m_alarm.label));

    // --- Time expression + date picker -------------------------------------
    m_timeEdit = new QLineEdit(m_alarm.command);
    m_timeEdit->setPlaceholderText(tr("in 5m · at 15:10 · every monday at 18:00"));
    m_timeEdit->setClearButtonEnabled(true);
    m_timeEdit->setToolTip(tr(
        "Same syntax as the main input, e.g.\n"
        "  in 5m · in 1h30 · at 15:10 · tomorrow 9:00\n"
        "  next friday 5pm · 2026-12-24 18:00\n"
        "  every 30m · every weekday at 9:00\n"
        "A trailing note moves to Label. Leading style words\n"
        "(silent, simple, max, notify) set Notification.\n"
        "Start with “disabled” to keep the new time paused.\n"
        "Changing the time arms the alarm again."));
    m_timeEdit->setMinimumWidth(m_timeEdit->fontMetrics().averageCharWidth() * 42);

    auto* pickButton = new QToolButton;
    const QIcon calIcon = QIcon::fromTheme(QStringLiteral("x-office-calendar"),
                                           QIcon::fromTheme(QStringLiteral("view-calendar")));
    if (calIcon.isNull())
        pickButton->setText(tr("…"));
    else
        pickButton->setIcon(calIcon);
    pickButton->setToolTip(tr("Pick a date and time"));
    pickButton->setAccessibleName(tr("Pick a date and time"));
    pickButton->setPopupMode(QToolButton::InstantPopup);
    pickButton->setAutoRaise(true);

    auto* pickMenu = new QMenu(pickButton);
    auto* pickWidget = new QWidget;
    auto* pickLayout = new QVBoxLayout(pickWidget);
    m_pickDate = new QCalendarWidget;
    m_pickDate->setGridVisible(false);
    m_pickTime = new QTimeEdit;
    m_pickTime->setDisplayFormat(QStringLiteral("HH:mm:ss"));
    auto* pickApply = new QPushButton(tr("Set"));
    auto* pickRow = new QHBoxLayout;
    pickRow->addWidget(new QLabel(tr("Time:")));
    pickRow->addWidget(m_pickTime, 1);
    pickRow->addWidget(pickApply);
    pickLayout->addWidget(m_pickDate);
    pickLayout->addLayout(pickRow);
    auto* pickAction = new QWidgetAction(pickMenu);
    pickAction->setDefaultWidget(pickWidget);
    pickMenu->addAction(pickAction);
    pickButton->setMenu(pickMenu);
    connect(pickMenu, &QMenu::aboutToShow, this, &EditAlarmDialog::preparePicker);
    connect(pickApply, &QPushButton::clicked, this, [this, pickMenu]() {
        applyPicker();
        pickMenu->close();
    });
    // Enter / double-click on a day picks it with the chosen time.
    connect(m_pickDate, &QCalendarWidget::activated, this, [this, pickMenu]() {
        applyPicker();
        pickMenu->close();
    });

    auto* timeRow = new QHBoxLayout;
    timeRow->setContentsMargins(0, 0, 0, 0);
    timeRow->setSpacing(4);
    timeRow->addWidget(m_timeEdit, 1);
    timeRow->addWidget(pickButton);

    m_preview = new QLabel;
    m_preview->setObjectName(QStringLiteral("preview"));
    m_preview->setTextFormat(Qt::RichText);
    m_preview->setWordWrap(true);
    m_preview->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_preview->setTextInteractionFlags(Qt::NoTextInteraction);
    // Stable height so the dialog does not jump between a countdown, a
    // pause/done line and a repeat rule, or while the clock ticks.
    // Padding lives inside this height; leave enough for three lines or the
    // last one is clipped.
    m_preview->setStyleSheet(QStringLiteral(
        "QLabel#preview {"
        "  background: palette(alternate-base);"
        "  border-radius: 6px;"
        "  padding: 4px 8px;"
        "}"));
    m_preview->setFixedHeight(m_preview->fontMetrics().lineSpacing() * 3 + 18);

    auto* timeBlock = new QVBoxLayout;
    timeBlock->setSpacing(4);
    timeBlock->addWidget(fieldCaption(tr("&Time"), m_timeEdit));
    timeBlock->addLayout(timeRow);
    timeBlock->addWidget(m_preview);

    // --- Label ---------------------------------------------------------------
    m_labelEdit = new QLineEdit(m_alarm.label);
    m_labelEdit->setPlaceholderText(tr("optional note"));
    m_labelEdit->setClearButtonEnabled(true);
    auto* labelBlock = new QVBoxLayout;
    labelBlock->setSpacing(4);
    labelBlock->addWidget(fieldCaption(tr("&Label"), m_labelEdit));
    labelBlock->addWidget(m_labelEdit);

    // --- Notification style + pause ------------------------------------------
    m_styleCombo = new QComboBox;
    auto addStyle = [this](const QString& label, int data, const QString& tip) {
        m_styleCombo->addItem(label, data);
        m_styleCombo->setItemData(m_styleCombo->count() - 1, tip, Qt::ToolTipRole);
    };
    addStyle(tr("Default"), -1, tr("Use the style from Settings"));
    addStyle(tr("Standard"), int(NotificationStyle::Standard),
             tr("Dialog with side blinkers and sound"));
    addStyle(tr("Simple"), int(NotificationStyle::Simple),
             tr("Dialog without side blinkers, with sound"));
    addStyle(tr("Fullscreen"), int(NotificationStyle::Fullscreen),
             tr("Flash the whole screen, with sound"));
    addStyle(tr("Silent"), int(NotificationStyle::Silent),
             tr("Side blinkers, no sound"));
    addStyle(tr("Tray only"), int(NotificationStyle::NotifyOnly),
             tr("System-tray notification, no dialog and no sound"));
    m_styleCombo->setCurrentIndex(std::max(
        0, m_styleCombo->findData(m_alarm.notificationStyle ? int(*m_alarm.notificationStyle) : -1)));
    m_styleCombo->setToolTip(m_styleCombo->currentData(Qt::ToolTipRole).toString());
    connect(m_styleCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        m_styleCombo->setToolTip(m_styleCombo->currentData(Qt::ToolTipRole).toString());
    });

    m_paused = new QCheckBox(tr("&Paused"));
    m_paused->setChecked(m_alarm.disabled);
    m_paused->setToolTip(tr(
        "Won't ring. Changing the time clears this; check it again to keep\n"
        "the new time paused. “disabled” at the start of the time does the same."));

    auto* styleRow = new QHBoxLayout;
    styleRow->setContentsMargins(0, 0, 0, 0);
    styleRow->setSpacing(12);
    styleRow->addWidget(m_styleCombo, 1);
    styleRow->addWidget(m_paused, 0, Qt::AlignVCenter);

    auto* styleBlock = new QVBoxLayout;
    styleBlock->setSpacing(4);
    styleBlock->addWidget(fieldCaption(tr("&Notification"), m_styleCombo));
    styleBlock->addLayout(styleRow);

    // Standard roles: platform button order (GNOME Cancel|Ok, Windows Ok|Cancel).
    m_buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok);
    connect(m_buttons, &QDialogButtonBox::accepted, this, [this]() {
        normalizeExpression();
        accept();
    });
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(12);
    layout->setSizeConstraint(QLayout::SetFixedSize);
    layout->addLayout(timeBlock);
    layout->addLayout(labelBlock);
    layout->addLayout(styleBlock);
    layout->addWidget(m_buttons);

    connect(m_timeEdit, &QLineEdit::textChanged, this, &EditAlarmDialog::timeChanged);
    connect(m_timeEdit, &QLineEdit::editingFinished, this, &EditAlarmDialog::normalizeExpression);
    connect(m_labelEdit, &QLineEdit::textChanged, this, &EditAlarmDialog::updatePreview);
    connect(m_styleCombo, &QComboBox::currentIndexChanged, this, &EditAlarmDialog::updatePreview);
    connect(m_paused, &QCheckBox::toggled, this, [this](bool checked) {
        // The checkbox wins over a pause word still sitting in the field.
        if (!m_rewriting && !checked) {
            const QString now = m_timeEdit->text().trimmed();
            const QString stripped = stripLeadingPause(now);
            if (stripped != now) {
                m_rewriting = true;
                m_timeEdit->setText(stripped);
                m_rewriting = false;
            }
        }
        updatePreview();
    });

    // Relative expressions ("in 5m") and the countdown move with the clock.
    m_refresh.setInterval(1000);
    connect(&m_refresh, &QTimer::timeout, this, &EditAlarmDialog::updatePreview);
    m_refresh.start();

    updatePreview();
    m_timeEdit->setFocus();
    m_timeEdit->selectAll();
}

std::optional<NotificationStyle> EditAlarmDialog::selectedStyle() const {
    const int style = m_styleCombo->currentData().toInt();
    if (style >= 0)
        return static_cast<NotificationStyle>(style);
    return std::nullopt;
}

AlarmEdit EditAlarmDialog::edit() const {
    AlarmEdit e;
    QString expr = m_timeEdit->text().trimmed();
    const bool changed = expr != m_alarm.command.trimmed();
    // Once the time changes, the expression alone decides Active vs Paused
    // (applyAlarmEdit ignores a stale state). The checkbox is folded in here:
    // checked prepends `disabled`, unchecked strips a pause word still typed.
    if (changed) {
        if (m_paused->isChecked()) {
            const auto opt = AlarmManager::parse(expr);
            if (!opt || !opt->disabled)
                expr = QStringLiteral("disabled ") + expr;
        } else {
            expr = stripLeadingPause(expr);
        }
    }
    e.expression = expr;
    e.label = m_labelEdit->text().trimmed();
    e.style = selectedStyle();
    if (!changed) {
        if (m_paused->isChecked())
            e.state = AlarmState::Disabled;
        else if (alarmState(m_alarm) == AlarmState::Done)
            e.state = AlarmState::Done;
        else
            e.state = AlarmState::Active;
    }
    return e;
}

void EditAlarmDialog::timeChanged() {
    if (!m_rewriting)
        syncPauseWithExpression();
    updatePreview();
}

void EditAlarmDialog::syncPauseWithExpression() {
    const QString text = m_timeEdit->text().trimmed();
    QSignalBlocker block(m_paused);
    if (text == m_alarm.command.trimmed()) {
        // Back to the original time: restore the pause it was opened with.
        m_paused->setChecked(m_alarm.disabled);
        return;
    }
    const auto opt = AlarmManager::parse(text);
    if (!opt)
        return; // half-typed; leave the box until it parses
    if (opt->disabled) {
        m_paused->setChecked(true);
        return;
    }
    // A different time arms the alarm. A note or style word on the same
    // time does not: the command is unchanged, so leave Paused as the user set it.
    if (opt->command.trimmed() != m_alarm.command.trimmed())
        m_paused->setChecked(false);
}

void EditAlarmDialog::normalizeExpression() {
    // Only touch text the user changed; the stored command stays as-is.
    const QString text = m_timeEdit->text().trimmed();
    if (text == m_alarm.command.trimmed())
        return;
    AlarmEdit e;
    e.expression = text;
    e.label = m_labelEdit->text();
    e.style = selectedStyle();
    if (!e.normalize(/*rearm=*/true))
        return;
    // Keep a pause the user checked after typing the time. The expression
    // itself wins when it says disabled (normalize already set that).
    const bool pause = e.state == AlarmState::Disabled || m_paused->isChecked();
    m_rewriting = true;
    {
        QSignalBlocker block(m_paused);
        m_paused->setChecked(pause);
    }
    if (e.expression != m_timeEdit->text())
        m_timeEdit->setText(e.expression);
    if (e.label != m_labelEdit->text())
        m_labelEdit->setText(e.label);
    const int styleData = e.style ? int(*e.style) : -1;
    m_styleCombo->setCurrentIndex(std::max(0, m_styleCombo->findData(styleData)));
    m_rewriting = false;
    updatePreview();
}

void EditAlarmDialog::updatePreview() {
    const AlarmEditOutcome out = applyAlarmEdit(m_alarm, m_alarm.command, edit());
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(out.alarm.has_value());

    if (!out.alarm) {
        m_preview->setText(colored(this, out.error.toHtmlEscaped()) + QStringLiteral("<br><small>")
                           + tr("Try: in 5m · at 15:10 · tomorrow 9:00")
                                 .toHtmlEscaped()
                           + QStringLiteral("</small>"));
        return;
    }

    const Alarm& a = *out.alarm;
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    const QDateTime when = a.scheduledUtc.isValid() ? a.scheduledUtc : a.triggerUtc;
    const QString whenHtml = formatLocal(when).toHtmlEscaped();

    QString status;
    switch (alarmState(a)) {
    case AlarmState::Done:
        status = tr("Done");
        break;
    case AlarmState::Disabled:
        status = tr("Paused");
        break;
    case AlarmState::Active:
        if (a.triggerUtc <= nowUtc)
            status = colored(this, tr("Overdue · rings now").toHtmlEscaped());
        else if (a.snoozed)
            status = tr("Snoozed · rings in %1").arg(a.remainingString(nowUtc).toHtmlEscaped());
        else
            status = tr("Rings in %1").arg(a.remainingString(nowUtc).toHtmlEscaped());
        break;
    }

    QString html = QStringLiteral("<b>%1</b><br>%2").arg(whenHtml, status);
    if (a.recurrence.isRecurring()) {
        html += QStringLiteral("<br><small>%1</small>")
                    .arg(tr("Repeats %1").arg(a.recurrence.describe().toHtmlEscaped()));
    }
    m_preview->setText(html);
}

void EditAlarmDialog::preparePicker() {
    const AlarmEditOutcome out = applyAlarmEdit(m_alarm, m_alarm.command, edit());
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    QDateTime start;
    if (out.alarm && out.alarm->scheduledUtc.isValid() && out.alarm->scheduledUtc > nowUtc) {
        start = out.alarm->scheduledUtc.toLocalTime();
    } else {
        // Next full hour from now
        const QDateTime now = QDateTime::currentDateTime();
        start = QDateTime(now.date(), QTime(now.time().hour(), 0)).addSecs(3600);
    }
    m_pickDate->setSelectedDate(start.date());
    m_pickTime->setTime(start.time());
    m_pickDate->setFocus();
}

void EditAlarmDialog::applyPicker() {
    const QTime t = m_pickTime->time();
    const QString time = t.toString(t.second() ? QStringLiteral("HH:mm:ss")
                                               : QStringLiteral("HH:mm"));
    m_timeEdit->setText(m_pickDate->selectedDate().toString(QStringLiteral("yyyy-MM-dd"))
                        + QLatin1Char(' ') + time);
    m_timeEdit->setFocus();
}
