// The RTL_LAB serial commands of the CoreP4X RF Lab, included by rf_lab_compact.cpp in orcsdr::rf_lab. Same commands and
// replies as rf_lab.cpp; the frequency, rate and ppm limits are the driver's own constants.

bool process_command(const char* command, char* response, size_t response_size) {
  if (!command || !response || !response_size) return false;
  if (strcmp(command, "RTL_LAB OPEN") == 0) {
    strlcpy(response, "RTL_LAB_OPEN_REQUEST", response_size); return true;
  }
  if (strcmp(command, "RTL_LAB CLOSE") == 0) {
    request_close(); strlcpy(response, "RTL_LAB_OK close=queued", response_size); return true;
  }
  if (strcmp(command, "RTL_LAB STATUS") == 0) {
    const Runtime r = runtime();
    snprintf(response, response_size,
             "RTL_LAB_STATUS active=%d page=%s source=%d frequency_hz=%lu sample_rate_sps=%lu ppm=%d mode=%s gain_tenth_db=%d rtl_agc=%d bias=%d keep=%d",
             active(), page_name(g_page), r.source_available,
             static_cast<unsigned long>(r.frequency_hz),
             static_cast<unsigned long>(r.sample_rate_sps), r.ppm,
             r.gain_mode == GainMode::automatic ? "AUTO" : "MANUAL",
             r.gain_tenth_db, r.rtl_agc, r.bias_tee, g_keep_settings);
    return true;
  }
  if (strncmp(command, "RTL_LAB PAGE ", 13) == 0) {
    Page next{};
    if (!parse_page(command + 13, &next)) {
      strlcpy(response, "RTL_LAB_ERROR page", response_size); return true;
    }
    select_page(next);
    snprintf(response, response_size, "RTL_LAB_OK page=%s", page_name(next)); return true;
  }
  if (strcmp(command, "RTL_LAB SELF_CHECK") == 0) {
    snprintf(response, response_size, "RTL_LAB_SELF_CHECK pass=%d", self_check()); return true;
  }
  if (strcmp(command, "RTL_LAB ACTION bias_ack") == 0) {
    g_bias_cli_ack_until_ms = millis() + 30000;
    strlcpy(response,
            generic_blog_v3(runtime())
                ? "RTL_LAB_OK bias_ack=30s warning=disconnect_dc_short_loads,"
                  "generic_blog_v3_bias_circuit_not_guaranteed"
                : "RTL_LAB_OK bias_ack=30s warning=disconnect_dc_short_loads",
            response_size);
    return true;
  }
  if (strcmp(command, "RTL_LAB GET frequency_hz") == 0 ||
      strcmp(command, "RTL_LAB GET sample_rate_sps") == 0 ||
      strcmp(command, "RTL_LAB GET ppm") == 0 ||
      strcmp(command, "RTL_LAB GET gain_tenth_db") == 0 ||
      strcmp(command, "RTL_LAB GET gain_mode") == 0 ||
      strcmp(command, "RTL_LAB GET rtl_agc") == 0 ||
      strcmp(command, "RTL_LAB GET bias_tee") == 0) {
    const Runtime r = runtime();
    const char* id = command + 12;
    long value = 0;
    if (strcmp(id, "frequency_hz") == 0) value = r.frequency_hz;
    else if (strcmp(id, "sample_rate_sps") == 0) value = r.sample_rate_sps;
    else if (strcmp(id, "ppm") == 0) value = r.ppm;
    else if (strcmp(id, "gain_tenth_db") == 0) value = r.gain_tenth_db;
    else if (strcmp(id, "gain_mode") == 0) value = r.gain_mode == GainMode::manual;
    else if (strcmp(id, "rtl_agc") == 0) value = r.rtl_agc;
    else value = r.bias_tee;
    snprintf(response, response_size, "RTL_LAB_VALUE id=%s value=%ld", id, value);
    return true;
  }
  if (strcmp(command, "RTL_LAB ACTION calibrate") == 0) {
    if (!g_reference.configured || !runtime().source_available ||
        !g_snapshot.source_stable) {
      strlcpy(response, "RTL_LAB_ERROR reference_or_source_unavailable", response_size);
      return true;
    }
    g_reference.dbm_offset = g_reference.source_dbm - g_reference.path_loss_db -
                             g_snapshot.channel_power_dbfs;
    g_reference.calibrated = true;
    g_reference.calibration_runtime = runtime();
    strlcpy(response, "RTL_LAB_OK calibration=reference_estimated", response_size);
    g_dirty = true;
    return true;
  }
  if (strcmp(command, "RTL_LAB REFERENCE STATUS") == 0) {
    snprintf(response, response_size,
             "RTL_LAB_REFERENCE configured=%d frequency_hz=%lu source_dbm=%.2f path_loss_db=%.2f tolerance_db=%.2f calibrated=%d",
             g_reference.configured, static_cast<unsigned long>(g_reference.frequency_hz),
             static_cast<double>(g_reference.source_dbm),
             static_cast<double>(g_reference.path_loss_db),
             static_cast<double>(g_reference.tolerance_db), g_reference.calibrated);
    return true;
  }
  if (strcmp(command, "RTL_LAB REFERENCE CLEAR") == 0) {
    g_reference = {}; g_dirty = true;
    strlcpy(response, "RTL_LAB_OK reference=cleared", response_size); return true;
  }
  unsigned long reference_hz = 0;
  float source_dbm = 0, path_loss_db = 0, tolerance_db = 0;
  char note[48]{};
  const int reference_fields = sscanf(command, "RTL_LAB REFERENCE SET %lu %f %f %f %47[^\n]",
                                      &reference_hz, &source_dbm, &path_loss_db,
                                      &tolerance_db, note);
  if (reference_fields >= 4) {
    if (!std::isfinite(source_dbm) || !std::isfinite(path_loss_db) ||
        !std::isfinite(tolerance_db) || reference_hz < ESP_RTL_SDR_FREQ_MIN_HZ ||
        reference_hz > ESP_RTL_SDR_FREQ_MAX_HZ ||
        source_dbm > 20 || source_dbm < -180 || path_loss_db < 0 ||
        path_loss_db > 200 || tolerance_db < 0 || tolerance_db > 100 ||
        (reference_fields == 5 && !safe_note(note))) {
      strlcpy(response, "RTL_LAB_ERROR reference", response_size); return true;
    }
    g_reference = {};
    g_reference.configured = true;
    g_reference.frequency_hz = static_cast<uint32_t>(reference_hz);
    g_reference.source_dbm = source_dbm;
    g_reference.path_loss_db = path_loss_db;
    g_reference.tolerance_db = tolerance_db;
    if (reference_fields == 5) strlcpy(g_reference.note, note, sizeof(g_reference.note));
    g_dirty = true;
    strlcpy(response, "RTL_LAB_OK reference=configured calibration=invalid", response_size);
    return true;
  }
  if (strncmp(command, "RTL_LAB SNAPSHOT", 16) == 0 &&
      (command[16] == '\0' || command[16] == ' ')) {
    const char* note_value = command[16] == ' ' ? command + 17 : nullptr;
    if (note_value && !safe_note(note_value)) {
      strlcpy(response, "RTL_LAB_ERROR note", response_size); return true;
    }
    snprintf(response, response_size, "RTL_LAB_%s snapshot=%s",
             snapshot_session(note_value) ? "OK" : "ERROR",
             g_save_pending.load(std::memory_order_acquire) ? "queued" : "unavailable");
    return true;
  }
  unsigned long seconds = 0;
  if (sscanf(command, "RTL_LAB RUN START %lu", &seconds) == 1 ||
      strcmp(command, "RTL_LAB RUN START") == 0) {
    if (seconds > kMaxReadings / 5) {
      strlcpy(response, "RTL_LAB_ERROR duration", response_size); return true;
    }
    snprintf(response, response_size, "RTL_LAB_%s run=%s",
             start_run(static_cast<uint32_t>(seconds)) ? "OK" : "ERROR",
             g_run_active ? "started" : "unavailable");
    return true;
  }
  if (strncmp(command, "RTL_LAB RUN MARK", 16) == 0) {
    const char* mark = command[16] == ' ' ? command + 17 : "CLI MARKER";
    if (!g_run_active || g_reading_count >= kMaxReadings || !safe_note(mark)) {
      strlcpy(response, "RTL_LAB_ERROR marker", response_size); return true;
    }
    g_readings[g_reading_count++] = make_reading(millis(), mark, true);
    strlcpy(response, "RTL_LAB_OK marker=recorded", response_size); return true;
  }
  if (strcmp(command, "RTL_LAB RUN STOP") == 0) {
    const bool ok = finish_run(g_run_paused ? "INCONCLUSIVE_SOURCE_LOST" : "RECORDED");
    snprintf(response, response_size, "RTL_LAB_%s run=%s", ok ? "OK" : "ERROR",
             ok ? "queued" : "inactive"); return true;
  }
  if (strcmp(command, "RTL_LAB RECIPE LIST") == 0) {
    strlcpy(response,
        "RTL_LAB_RECIPES identity transport rate_passport gain_quick gain_full tuner_auto rtl_agc ppm hf_path source_reconnect bias_off_on_off",
        response_size); return true;
  }
  if (strcmp(command, "RTL_LAB RECIPE STATUS") == 0) {
    snprintf(response, response_size, "RTL_LAB_RECIPE id=%s status=%s", g_recipe,
             g_recipe_status); return true;
  }
  if (strcmp(command, "RTL_LAB RECIPE CANCEL") == 0) {
    if (strcmp(g_recipe, "bias_off_on_off") == 0) queue(ActionKind::bias_tee, 0);
    if (g_run_active) cancel_run();
    else { strlcpy(g_recipe, "NONE", sizeof(g_recipe));
           strlcpy(g_recipe_status, "CANCELLED", sizeof(g_recipe_status)); }
    strlcpy(response, "RTL_LAB_OK recipe=cancelled", response_size); return true;
  }
  if (strcmp(command, "RTL_LAB RECIPE CONFIRM_BIAS_SAFE") == 0) {
    if (strcmp(g_recipe, "bias_off_on_off") != 0 || g_bias_stage != 1) {
      strlcpy(response, "RTL_LAB_ERROR recipe=not_waiting_for_bias_confirmation",
              response_size); return true;
    }
    if (g_bias_volts[0] > 0.2f) {
      queue(ActionKind::bias_tee, 0);
      finish_run("FAIL_INITIAL_OFF_VOLTAGE");
      strlcpy(g_recipe, "NONE", sizeof(g_recipe));
      strlcpy(g_recipe_status, "FAIL_INITIAL_OFF_VOLTAGE", sizeof(g_recipe_status));
      strlcpy(response, "RTL_LAB_OK recipe=bias_off_on_off status=failed_initial_off",
              response_size); return true;
    }
    queue(ActionKind::bias_tee, 1);
    g_bias_stage = 2;
    strlcpy(g_recipe_status, "ENTER_ON_VOLTS", sizeof(g_recipe_status));
    strlcpy(response, "RTL_LAB_OK recipe=bias_off_on_off status=measure_on_volts",
            response_size); return true;
  }
  float entered_volts = 0;
  if (sscanf(command, "RTL_LAB RECIPE INPUT %f", &entered_volts) == 1) {
    if (!std::isfinite(entered_volts) || strcmp(g_recipe, "bias_off_on_off") != 0 ||
        entered_volts < 0 ||
        entered_volts > 20 || (g_bias_stage != 0 && g_bias_stage != 2 && g_bias_stage != 3)) {
      strlcpy(response, "RTL_LAB_ERROR recipe=input_not_expected", response_size); return true;
    }
    const uint8_t input_stage = g_bias_stage;
    char marker[40];
    if (g_bias_stage == 0) {
      g_bias_volts[0] = entered_volts;
      snprintf(marker, sizeof(marker), "BIAS OFF %.3f V", static_cast<double>(entered_volts));
      g_bias_stage = 1;
      strlcpy(g_recipe_status, "CONFIRM_SAFE_FOR_ON", sizeof(g_recipe_status));
    } else if (g_bias_stage == 2) {
      g_bias_volts[1] = entered_volts;
      snprintf(marker, sizeof(marker), "BIAS ON %.3f V", static_cast<double>(entered_volts));
      queue(ActionKind::bias_tee, 0);
      g_bias_stage = 3;
      strlcpy(g_recipe_status, "ENTER_FINAL_OFF_VOLTS", sizeof(g_recipe_status));
    } else {
      g_bias_volts[2] = entered_volts;
      snprintf(marker, sizeof(marker), "BIAS FINAL OFF %.3f V",
               static_cast<double>(entered_volts));
    }
    if (g_readings && g_reading_count < kMaxReadings)
      g_readings[g_reading_count++] = make_reading(millis(), marker, true);
    if (input_stage == 3) {
      const bool pass = bias_voltage_pass(g_bias_volts[0], g_bias_volts[1],
                                          g_bias_volts[2]);
      const bool saved = finish_run(pass ? "PASS" : "FAIL_VOLTAGE_RANGE");
      strlcpy(g_recipe, "NONE", sizeof(g_recipe));
      strlcpy(g_recipe_status, !saved ? "SAVE_FAILED" :
              (pass ? "PASS" : "FAIL_VOLTAGE_RANGE"),
              sizeof(g_recipe_status));
    }
    snprintf(response, response_size, "RTL_LAB_OK recipe=bias_off_on_off status=%s",
             g_recipe_status); return true;
  }
  char recipe[32]{};
  if (sscanf(command, "RTL_LAB RECIPE START %31s", recipe) == 1) {
    if (strcmp(recipe, "identity") == 0) {
      const Runtime r = runtime();
      const bool pass = r.driver_version[0] && r.capabilities;
      const bool ok = snapshot_result("IDENTITY CAPABILITY INVENTORY", pass ? "PASS" : "FAIL");
      strlcpy(g_recipe_status, ok ? (pass ? "PASS" : "FAIL") : "BUSY", sizeof(g_recipe_status));
      snprintf(response, response_size, "RTL_LAB_%s recipe=identity status=%s",
               ok ? "OK" : "ERROR", g_recipe_status); return true;
    }
    if (strcmp(recipe, "transport") == 0) {
      const Runtime r = runtime();
      if (!start_run(10, "TRANSPORT BASELINE")) {
        strlcpy(response, "RTL_LAB_ERROR recipe=busy_or_no_sd", response_size); return true;
      }
      strlcpy(g_recipe, recipe, sizeof(g_recipe));
      strlcpy(g_recipe_status, "RUNNING_10_SECONDS", sizeof(g_recipe_status));
      g_recipe_usb_overruns = r.usb_overruns;
      g_recipe_consumer_drops = r.consumer_drops;
      strlcpy(response, "RTL_LAB_OK recipe=transport status=running", response_size);
      return true;
    }
    if (strcmp(recipe, "source_reconnect") == 0) {
      if (!runtime().source_available || !start_run(0, "SOURCE RECONNECT BASELINE")) {
        strlcpy(response, "RTL_LAB_ERROR recipe=source_or_sd_unavailable", response_size);
        return true;
      }
      strlcpy(g_recipe, recipe, sizeof(g_recipe));
      strlcpy(g_recipe_status, "WAITING_FOR_SOURCE_LOSS", sizeof(g_recipe_status));
      strlcpy(response, "RTL_LAB_OK recipe=source_reconnect status=disconnect_source",
              response_size);
      return true;
    }
    if (strcmp(recipe, "bias_off_on_off") == 0) {
      if (!has_cap(ESP_RTL_SDR_CAP_BIAS_TEE) ||
          !start_run(0, "BIAS OFF-ON-OFF")) {
        strlcpy(response, "RTL_LAB_ERROR recipe=capability_or_sd_unavailable",
                response_size); return true;
      }
      g_bias_volts[0] = g_bias_volts[1] = g_bias_volts[2] = 0;
      g_bias_stage = 0;
      strlcpy(g_recipe, recipe, sizeof(g_recipe));
      strlcpy(g_recipe_status, "ENTER_INITIAL_OFF_VOLTS", sizeof(g_recipe_status));
      queue(ActionKind::bias_tee, 0);
      strlcpy(response,
          "RTL_LAB_OK recipe=bias_off_on_off status=measure_off_volts_then_RECIPE_INPUT",
          response_size); return true;
    }
    constexpr const char* carrier_recipes[] = {
        "gain_quick", "gain_full", "tuner_auto", "rtl_agc", "ppm", "hf_path"};
    bool carrier_recipe = false;
    for (const char* candidate : carrier_recipes)
      carrier_recipe |= strcmp(recipe, candidate) == 0;
    const bool known_guided = carrier_recipe || strcmp(recipe, "rate_passport") == 0;
    if (!known_guided) {
      strlcpy(response, "RTL_LAB_ERROR recipe=unknown", response_size); return true;
    }
    const char* reason = carrier_recipe && !g_reference.configured
        ? "INCONCLUSIVE_REFERENCE_UNAVAILABLE"
        : "INCONCLUSIVE_MANUAL_STEP_REQUIRED";
    snapshot_result(recipe, reason);
    strlcpy(g_recipe_status, reason, sizeof(g_recipe_status));
    snprintf(response, response_size, "RTL_LAB_OK recipe=%s status=%s", recipe, reason);
    return true;
  }
  if (strcmp(command, "RTL_LAB RECORDS LIST") == 0) {
    snprintf(response, response_size, "RTL_LAB_RECORDS count=%u newest=%s result=%s",
             static_cast<unsigned>(g_recent_count), g_recent_count ? g_recent_ids[0] : "none",
             g_recent_count ? g_recent_results[0] : "none"); return true;
  }
  char record_id[32]{};
  if (sscanf(command, "RTL_LAB RECORDS SHOW %31s", record_id) == 1) {
    for (size_t i = 0; i < g_recent_count; ++i) {
      if (strcmp(record_id, g_recent_ids[i]) == 0) {
        snprintf(response, response_size, "RTL_LAB_RECORD id=%s result=%s path=/orcsdr/rf_lab/%s",
                 record_id, g_recent_results[i], record_id); return true;
      }
    }
    strlcpy(response, "RTL_LAB_ERROR record=not_found", response_size); return true;
  }
  char id[40]{};
  long value = 0;
  if (sscanf(command, "RTL_LAB SET %39s %ld", id, &value) == 2) {
    ActionKind kind = ActionKind::none;
    if (strcmp(id, "frequency_hz") == 0 && value >= static_cast<long>(ESP_RTL_SDR_FREQ_MIN_HZ) &&
        value <= static_cast<long>(ESP_RTL_SDR_FREQ_MAX_HZ) &&
        has_cap(ESP_RTL_SDR_CAP_RETUNE)) kind = ActionKind::tune_hz;
    else if (strcmp(id, "sample_rate_sps") == 0 &&
             value > 0 && esp_rtl_sdr_is_rate_supported(static_cast<uint32_t>(value)) &&
             has_cap(ESP_RTL_SDR_CAP_CONTINUOUS_RATE)) kind = ActionKind::sample_rate_sps;
    else if (strcmp(id, "ppm") == 0 && value >= ESP_RTL_SDR_PPM_MIN && value <= ESP_RTL_SDR_PPM_MAX &&
             has_cap(ESP_RTL_SDR_CAP_FREQ_CORRECTION)) kind = ActionKind::ppm;
    else if (strcmp(id, "gain_tenth_db") == 0 && valid_gain(runtime(), value) &&
             has_cap(ESP_RTL_SDR_CAP_GAIN)) kind = ActionKind::gain_tenth_db;
    else if (strcmp(id, "gain_mode") == 0 && (value == 0 || value == 1) &&
             has_cap(value ? ESP_RTL_SDR_CAP_GAIN : ESP_RTL_SDR_CAP_GAIN_AUTO)) kind = ActionKind::gain_mode;
    else if (strcmp(id, "rtl_agc") == 0 && (value == 0 || value == 1) &&
             has_cap(ESP_RTL_SDR_CAP_RTL_AGC)) kind = ActionKind::rtl_agc;
    else if (strcmp(id, "bias_tee") == 0 && value == 0 &&
             has_cap(ESP_RTL_SDR_CAP_BIAS_TEE)) kind = ActionKind::bias_tee;
    else if (strcmp(id, "bias_tee") == 0 && value == 1 &&
             has_cap(ESP_RTL_SDR_CAP_BIAS_TEE) &&
             static_cast<int32_t>(g_bias_cli_ack_until_ms - millis()) > 0) {
      kind = ActionKind::bias_tee;
      g_bias_cli_ack_until_ms = 0;
    }
    if (kind == ActionKind::none) {
      strlcpy(response, "RTL_LAB_ERROR invalid_or_unsafe", response_size); return true;
    }
    queue(kind, static_cast<int32_t>(value));
    snprintf(response, response_size, "RTL_LAB_OK id=%s queued=1", id); return true;
  }
  return false;
}
