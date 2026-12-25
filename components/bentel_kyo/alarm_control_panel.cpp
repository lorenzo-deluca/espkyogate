/*
 * espkyogate - ESPHome component for Bentel KYO alarms
 * Project started and maintained by Lorenzo De Luca (me@lorenzodeluca.dev)
 * Special thanks for ESPHome native component refactor to Rui Marinho (ruipmarinho@gmail.com)
 *
 * GNU Affero General Public License v3.0
 */

#include "alarm_control_panel.h"

namespace esphome {
namespace bentel_kyo {

static const char *const TAG_ACP = "bentel_kyo.alarm_panel";

// Preference key of the wrong code count; the partition number is added to it
static const uint32_t CODE_FAILURES_PREF_KEY = 0x4B594F00;

void BentelKyoAlarmPanel::setup() {
  ESP_LOGD(TAG_ACP, "Setting up alarm panel for partition %d", this->partition_);

  if (this->codes_.empty())
    return;
  // Keep the count across reboots, or restarting the device would allow new attempts
  this->code_failures_pref_ = global_preferences->make_preference<uint8_t>(CODE_FAILURES_PREF_KEY + this->partition_);
  uint8_t failures = 0;
  if (this->code_failures_pref_.load(&failures))
    this->code_lockout_.restore(failures, millis());
}

void BentelKyoAlarmPanel::dump_config() {
  ESP_LOGCONFIG(TAG_ACP, "Bentel KYO Alarm Panel:");
  ESP_LOGCONFIG(TAG_ACP, "  Partition: %d", this->partition_);
}

uint32_t BentelKyoAlarmPanel::get_supported_features() const {
  return alarm_control_panel::ACP_FEAT_ARM_HOME |
         alarm_control_panel::ACP_FEAT_ARM_AWAY |
         alarm_control_panel::ACP_FEAT_ARM_NIGHT;
}

bool BentelKyoAlarmPanel::is_code_valid_(const optional<std::string> &code) const {
  if (this->codes_.empty())
    return true;
  if (!code.has_value() || code.value().empty())
    return false;
  for (const auto &c : this->codes_) {
    if (c == code.value())
      return true;
  }
  return false;
}

bool BentelKyoAlarmPanel::check_code_(const optional<std::string> &code, const char *action) {
  if (this->codes_.empty())
    return true;

  // While locked even a valid code is refused, or guessing could go on
  const uint32_t remaining_ms = this->code_lockout_.remaining_ms(millis());
  if (remaining_ms > 0) {
    ESP_LOGW(TAG_ACP, "Code for %s on partition %d refused: too many wrong codes, try again in %u s", action,
             this->partition_, (unsigned) ((remaining_ms + 999) / 1000));
    return false;
  }

  if (this->is_code_valid_(code)) {
    if (this->code_lockout_.failures() > 0) {
      this->code_lockout_.reset();
      this->save_code_failures_();
    }
    return true;
  }

  ESP_LOGW(TAG_ACP, "Invalid code for %s on partition %d", action, this->partition_);
  // A missing code is not a guess
  if (code.has_value() && !code.value().empty()) {
    this->code_lockout_.record_failure(millis());
    this->save_code_failures_();
  }
  return false;
}

void BentelKyoAlarmPanel::save_code_failures_() {
  const uint8_t failures = this->code_lockout_.failures();
  this->code_failures_pref_.save(&failures);
}

void BentelKyoAlarmPanel::control(const alarm_control_panel::AlarmControlPanelCall &call) {
  if (!call.get_state().has_value())
    return;

  auto state = *call.get_state();
  auto code = call.get_code();

  // Validate code for disarm (always required if codes are configured)
  if (state == alarm_control_panel::ACP_STATE_DISARMED && !this->check_code_(code, "disarm"))
    return;

  // Validate code for arm (only if requires_code_to_arm is set)
  if (state != alarm_control_panel::ACP_STATE_DISARMED &&
      state != alarm_control_panel::ACP_STATE_TRIGGERED &&
      this->requires_code_to_arm_ && !this->check_code_(code, "arm"))
    return;

  switch (state) {
    case alarm_control_panel::ACP_STATE_ARMED_AWAY:
      // Total arm
      this->parent_->arm_partition(this->partition_, 1);
      break;
    case alarm_control_panel::ACP_STATE_ARMED_HOME:
      // Partial arm
      this->parent_->arm_partition(this->partition_, 2);
      break;
    case alarm_control_panel::ACP_STATE_ARMED_NIGHT:
      // Partial arm with delay 0
      this->parent_->arm_partition(this->partition_, 3);
      break;
    case alarm_control_panel::ACP_STATE_DISARMED:
      this->parent_->disarm_partition(this->partition_);
      break;
    case alarm_control_panel::ACP_STATE_TRIGGERED:
      this->publish_state(alarm_control_panel::ACP_STATE_TRIGGERED);
      break;
    default:
      break;
  }
}

void BentelKyoAlarmPanel::invalidate_state() {
  // Clear the internal state and mark it as invalid to signal unknown state.
  this->set_has_state(false);
}

void BentelKyoAlarmPanel::update_state_from_hub() {
  if (this->parent_ == nullptr)
    return;

  uint8_t idx = this->partition_ - 1;  // Convert to 0-based

  // Map KYO state to ESPHome alarm_control_panel state
  // Priority: disarmed (if set, alarm is acknowledged) > triggered > armed states
  // Note: partition_alarm_ bit persists after disarming until alarm memory is reset.
  // If the partition is disarmed, the alarm has been acknowledged — show DISARMED.
  alarm_control_panel::AlarmControlPanelState new_state;

  if (this->parent_->partition_disarmed_[idx]) {
    new_state = alarm_control_panel::ACP_STATE_DISARMED;
  } else if (this->parent_->partition_alarm_[idx]) {
    new_state = alarm_control_panel::ACP_STATE_TRIGGERED;
  } else if (this->parent_->partition_armed_total_[idx]) {
    new_state = alarm_control_panel::ACP_STATE_ARMED_AWAY;
  } else if (this->parent_->partition_armed_partial_[idx]) {
    new_state = alarm_control_panel::ACP_STATE_ARMED_HOME;
  } else if (this->parent_->partition_armed_partial_delay0_[idx]) {
    new_state = alarm_control_panel::ACP_STATE_ARMED_NIGHT;
  } else {
    // No state bits set — keep current state
    return;
  }

  if (new_state != this->get_state()) {
    this->publish_state(new_state);
  }
}

}  // namespace bentel_kyo
}  // namespace esphome
