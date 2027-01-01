#include "control_program.h"
#include "rtc_condition_json.h"
#include <string.h>

bool ControlProgram::fromJson(JsonVariantConst json)
{
    // Flutter ControlProgram.fromJson():
    // RTC needs v3+; I/Q/M encoded references need v4. Legacy formats remain readable.

    if (!json.is<JsonObjectConst>())
    {
        return false;
    }

    if (!json["formatVersion"].is<int>()) return false;
    int version = json["formatVersion"].as<int>();

    if (version != 1 && version != 2 && version != 3 && version != 4 && version != 5)
    {
        return false;
    }

    if (!json["name"].is<const char *>())
    {
        return false;
    }

    String parsedName = json["name"].as<String>();
    std::vector<ControlBlock> parsedBlocks;
    AnalogInputConfig parsedAnalog;
    if (!json["analogInputs"].isNull()) {
        if (version != 5 || !json["analogInputs"].is<JsonArrayConst>()) return false;
        const auto settings = json["analogInputs"].as<JsonArrayConst>();
        if (settings.size() > 1) return false; // A1 only, no phantom channels.
        for (JsonVariantConst j : settings) {
            if (!j.is<JsonObjectConst>() || !j["channel"].is<int>() || j["channel"].as<int>() != 1 ||
                !j["type"].is<const char*>() || !j["engineeringMin"].is<int64_t>() ||
                !j["engineeringMax"].is<int64_t>() || !j["unit"].is<const char*>() ||
                !j["decimals"].is<int>()) return false;
            const char *type = j["type"].as<const char*>();
            if (strcmp(type, "voltage") == 0) parsedAnalog.type = LYNRA_ANALOG_0_10V;
            else if (strcmp(type, "current") == 0) parsedAnalog.type = LYNRA_ANALOG_4_20MA;
            else return false;
            const int decimals = j["decimals"].as<int>();
            const char *unit = j["unit"].as<const char*>();
            // Dart limits to 16 UTF-16 code units; cap UTF-8 storage separately.
            if (decimals < 0 || decimals > 6 || strlen(unit) > 48) return false;
            parsedAnalog.decimals = static_cast<uint8_t>(decimals);
            parsedAnalog.unit = unit;
            parsedAnalog.engineeringMin = j["engineeringMin"].as<int64_t>();
            parsedAnalog.engineeringMax = j["engineeringMax"].as<int64_t>();
            parsedAnalog.configured = true;
            if (!parsedAnalog.valid()) return false;
        }
    }

    if (version == 2 || version == 3 || version == 4 || version == 5)
    {
        JsonArrayConst blocks = json["controlBlocks"].as<JsonArrayConst>();

        if (blocks.isNull())
        {
            return false;
        }

        parsedBlocks.reserve(blocks.size());
        for (JsonObjectConst blockJson : blocks)
        {
            if (!blockJson["id"].is<const char *>())
            {
                return false;
            }

            parsedBlocks.emplace_back();
            auto &block = parsedBlocks.back();
            block.id = blockJson["id"].as<String>();
            JsonArrayConst groups = blockJson["groups"].as<JsonArrayConst>();

            if (groups.isNull())
            {
                return false;
            }

            block.groups.reserve(groups.size());
            for (JsonObjectConst groupJson : groups)
            {
                if (!groupJson["id"].is<const char *>())
                {
                    return false;
                }

                block.groups.emplace_back();
                auto &group = block.groups.back();
                group.id = groupJson["id"].as<String>();
                auto parseEnum = [](JsonVariantConst value,
                                    const char *const *names,
                                    int count,
                                    int &result) -> bool
                {
                    if (!value.is<const char *>())
                        return false;

                    const char *text = value.as<const char *>();

                    for (int i = 0; i < count; ++i)
                    {
                        if (strcmp(text, names[i]) == 0)
                        {
                            result = i;
                            return true;
                        }
                    }
                    return false;
                };

                int parsed = 0;

                static const char *const logicNames[] = {"and", "or", "xor", "nand", "nor", "not"};
                if (!groupJson["logicOperator"].isNull() && !parseEnum(groupJson["logicOperator"], logicNames, 6, parsed))
                    return false;
                group.logicOperator = static_cast<LogicOperator>(parsed);

                static const char *const behaviorNames[] = {"followCondition", "latch"};
                if (!parseEnum(groupJson["outputBehavior"], behaviorNames, 2, parsed))
                    return false;
                group.outputBehavior = static_cast<OutputBehavior>(parsed);

                static const char *const policyNames[] = {"once", "repeat"};
                if (!parseEnum(groupJson["runPolicy"], policyNames, 2, parsed))
                    return false;
                group.runPolicy = static_cast<RuleRunPolicy>(parsed);

                static const char *const modeNames[] = {"continuous", "triggered"};
                if (!parseEnum(groupJson["executionMode"], modeNames, 2, parsed))
                    return false;
                group.executionMode = static_cast<RuleExecutionMode>(parsed);

                static const char *const retriggerNames[] = {"ignore", "restart"};
                if (!parseEnum(groupJson["retriggerBehavior"], retriggerNames, 2, parsed))
                    return false;
                group.retriggerBehavior = static_cast<RetriggerBehavior>(parsed);

                static const char *const lostNames[] = {"continueRunning", "cancel"};
                if (!parseEnum(groupJson["conditionLostBehavior"], lostNames, 2, parsed))
                    return false;
                group.conditionLostBehavior = static_cast<ConditionLostBehavior>(parsed);

                group.onDelayMs = groupJson["onDelayMs"] | 0;
                group.offDelayMs = groupJson["offDelayMs"] | 0;

                auto readConditions = [&](JsonArrayConst conditions, std::vector<InputCondition>& dest)->bool {
                static const char *const triggerNames[] = {
                    "highLevel",
                    "lowLevel",
                    "risingEdge",
                    "fallingEdge"};

                dest.reserve(conditions.size());
                for (JsonObjectConst conditionJson : conditions)
                {
                    if (!conditionJson["inputIndex"].is<int>())
                    {
                        return false;
                    }

                    dest.emplace_back();
                    auto &condition = dest.back();
                    condition.inputIndex = conditionJson["inputIndex"].as<int>();

                    if (condition.inputIndex < 1) return false;
                    if (condition.inputIndex == LYNRA_PLC_ANALOG_INPUT) {
                        if (version != 5 || !parsedAnalog.valid() ||
                            !conditionJson["trigger"].is<const char*>() ||
                            strcmp(conditionJson["trigger"].as<const char*>(), "highLevel") ||
                            !conditionJson["expectedState"].is<bool>() ||
                            !conditionJson["expectedState"].as<bool>() ||
                            (!conditionJson["negated"].isNull() &&
                             (!conditionJson["negated"].is<bool>() || conditionJson["negated"].as<bool>()))) return false;
                        const auto a = conditionJson["analog"];
                        if (!a.is<JsonObjectConst>() || !a["channel"].is<int>() || a["channel"].as<int>() != 1 ||
                            !a["op"].is<const char*>() || !a["low"].is<int64_t>() ||
                            !a["high"].is<int64_t>() || !a["hysteresis"].is<int64_t>() ||
                            !a["unit"].is<const char*>() || !(parsedAnalog.unit == a["unit"].as<const char*>())) return false;
                        static const char *const names[] = {"ge","gt","le","lt","between","outside"};
                        int op;
                        if (!parseEnum(a["op"], names, 6, op)) return false;
                        condition.analog.channel = 1;
                        condition.analog.op = static_cast<uint8_t>(op);
                        condition.analog.low = a["low"].as<int64_t>();
                        condition.analog.high = a["high"].as<int64_t>();
                        condition.analog.hysteresis = a["hysteresis"].as<int64_t>();
                        if (!lynra_analog_binding_valid(&condition.analog)) return false;
                    } else if (!conditionJson["analog"].isNull()) return false;

                    if (condition.inputIndex == LYNRA_PLC_RTC_INPUT) {
                        if (version < 3 || !readRtcCondition(conditionJson["rtc"],condition.rtc))
                            return false;
                    } else if (!conditionJson["rtc"].isNull()) return false;

                    if (condition.inputIndex == LYNRA_PLC_RTC_INPUT &&
                        !conditionJson["expectedState"].isNull() &&
                        !conditionJson["expectedState"].is<bool>()) return false;
                    condition.expectedState =
                        conditionJson["expectedState"] | true;

                    if (conditionJson["trigger"].isNull())
                    {
                        condition.trigger = condition.expectedState
                                                ? ConditionTrigger::HighLevel
                                                : ConditionTrigger::LowLevel;
                    }
                    else
                    {
                        int triggerIndex = 0;

                        if (!parseEnum(
                                conditionJson["trigger"],
                                triggerNames,
                                4,
                                triggerIndex))
                        {
                            return false;
                        }

                        condition.trigger =
                            static_cast<ConditionTrigger>(triggerIndex);
                    }


                }

                    return true;
                };
                auto readOps = [&](JsonVariantConst value, std::vector<LogicOperator>& dest)->bool {
                    dest.reserve(value.as<JsonArrayConst>().size());
                    for (JsonVariantConst v : value.as<JsonArrayConst>()) { int n; if (!parseEnum(v, logicNames, 6, n)) return false; dest.push_back(static_cast<LogicOperator>(n)); } return true;
                };
                if (!readConditions(groupJson["conditions"].as<JsonArrayConst>(), group.conditions) || !readOps(groupJson["conditionOperators"], group.conditionOperators) || !readOps(groupJson["groupOperators"], group.groupOperators)) return false;
                if (!groupJson["groupsOperator"].isNull()) { if (!parseEnum(groupJson["groupsOperator"], logicNames, 6, parsed)) return false; group.groupsOperator = static_cast<LogicOperator>(parsed); }
                const auto subgroups = groupJson["conditionGroups"].as<JsonArrayConst>();
                group.conditionGroups.reserve(subgroups.size());
                for (JsonObjectConst j : subgroups) {
                    group.conditionGroups.emplace_back();
                    auto &sub = group.conditionGroups.back();
                    if (!j["logicOperator"].isNull()) { if (!parseEnum(j["logicOperator"], logicNames, 6, parsed)) return false; sub.logicOperator = static_cast<LogicOperator>(parsed); }
                    if (!readConditions(j["conditions"].as<JsonArrayConst>(), sub.conditions) || !readOps(j["conditionOperators"], sub.conditionOperators)) return false;

                }
                JsonArrayConst actions = groupJson["actions"].as<JsonArrayConst>();

                if (actions.isNull())
                {
                    return false;
                }

                static const char *const actionNames[] = {
                    "setOutput",
                    "delay",
                    "setLatch",
                    "resetLatch",
                    "toggleOutput",
                    "blinkOutput", "onDelay", "offDelay", "onOffDelay", "wipingRelay", "edgeWipingRelay", "asynchronousPulse", "randomGenerator", "stairwayTimer", "multipleFunctionTimer", "stopwatchTimer", "upDownCounter", "hoursCounter", "thresholdTrigger"};

                group.actions.reserve(actions.size());
                for (JsonObjectConst actionJson : actions)
                {
                    int actionType = 0;

                    if (!parseEnum(
                            actionJson["type"],
                            actionNames,
                            19,
                            actionType))
                    {
                        return false;
                    }

                    group.actions.emplace_back();
                    auto &action = group.actions.back();
                    action.type = static_cast<ControlActionType>(actionType);

                    if (action.type == ControlActionType::Delay)
                    {
                        action.durationMs = actionJson["durationMs"] | 1000;
                    }
                    else
                    {
                        if (version >= 4 && !actionJson["outputIndex"].is<int>()) return false;
                        action.outputIndex = actionJson["outputIndex"] | 1;

                        if (action.outputIndex < 1)
                        {
                            return false;
                        }

                        action.outputState = actionJson["outputState"] | true;

                        if (action.type == ControlActionType::BlinkOutput)
                        {
                            action.durationMs = actionJson["durationMs"] | 3000;
                            action.offDurationMs = actionJson["offDurationMs"] | 3000;
                        }
                    }

                    if (!actionJson["timerTMs"].isNull()) { if (!actionJson["timerTMs"].is<int64_t>()) return false; action.timerTMs = actionJson["timerTMs"].as<int64_t>(); }
                    if (!actionJson["timerTHMs"].isNull()) { if (!actionJson["timerTHMs"].is<int64_t>()) return false; action.timerTHMs = actionJson["timerTHMs"].as<int64_t>(); }
                    if (!actionJson["timerTLMs"].isNull()) { if (!actionJson["timerTLMs"].is<int64_t>()) return false; action.timerTLMs = actionJson["timerTLMs"].as<int64_t>(); }
                    if (!actionJson["timerWarningBeforeMs"].isNull()) { if (!actionJson["timerWarningBeforeMs"].is<int64_t>()) return false; action.timerWarningBeforeMs = actionJson["timerWarningBeforeMs"].as<int64_t>(); }
                    if (!actionJson["timerWarningOffMs"].isNull()) { if (!actionJson["timerWarningOffMs"].is<int64_t>()) return false; action.timerWarningOffMs = actionJson["timerWarningOffMs"].as<int64_t>(); }
                    if (!actionJson["timerN"].isNull()) { if (!actionJson["timerN"].is<int64_t>()) return false; action.timerN = actionJson["timerN"].as<int64_t>(); }
                    if (!actionJson["resetInputIndex"].isNull()) { if (!actionJson["resetInputIndex"].is<int64_t>()) return false; action.resetInputIndex = actionJson["resetInputIndex"].as<int64_t>(); }
                    if (!actionJson["counterInputIndex"].isNull()) { if (!actionJson["counterInputIndex"].is<int64_t>()) return false; action.counterInputIndex = actionJson["counterInputIndex"].as<int64_t>(); }
                    if (!actionJson["directionInputIndex"].isNull()) { if (!actionJson["directionInputIndex"].is<int64_t>()) return false; action.directionInputIndex = actionJson["directionInputIndex"].as<int64_t>(); }
                    if (!actionJson["counterStartValue"].isNull()) { if (!actionJson["counterStartValue"].is<int64_t>()) return false; action.counterStartValue = actionJson["counterStartValue"].as<int64_t>(); }
                    if (!actionJson["counterOn"].isNull()) { if (!actionJson["counterOn"].is<int64_t>()) return false; action.counterOn = actionJson["counterOn"].as<int64_t>(); }
                    if (!actionJson["counterOff"].isNull()) { if (!actionJson["counterOff"].is<int64_t>()) return false; action.counterOff = actionJson["counterOff"].as<int64_t>(); }
                    if (!actionJson["hoursEnableInputIndex"].isNull()) { if (!actionJson["hoursEnableInputIndex"].is<int64_t>()) return false; action.hoursEnableInputIndex = actionJson["hoursEnableInputIndex"].as<int64_t>(); }
                    if (!actionJson["hoursResetAllInputIndex"].isNull()) { if (!actionJson["hoursResetAllInputIndex"].is<int64_t>()) return false; action.hoursResetAllInputIndex = actionJson["hoursResetAllInputIndex"].as<int64_t>(); }
                    if (!actionJson["hoursTargetMs"].isNull()) { if (!actionJson["hoursTargetMs"].is<int64_t>()) return false; action.hoursTargetMs = actionJson["hoursTargetMs"].as<int64_t>(); }
                    if (!actionJson["thresholdInputIndex"].isNull()) { if (!actionJson["thresholdInputIndex"].is<int64_t>()) return false; action.thresholdInputIndex = actionJson["thresholdInputIndex"].as<int64_t>(); }
                    if (!actionJson["thresholdGateMs"].isNull()) { if (!actionJson["thresholdGateMs"].is<int64_t>()) return false; action.thresholdGateMs = actionJson["thresholdGateMs"].as<int64_t>(); }
                    if (!actionJson["thresholdOn"].isNull()) { if (!actionJson["thresholdOn"].is<int64_t>()) return false; action.thresholdOn = actionJson["thresholdOn"].as<int64_t>(); }
                    if (!actionJson["thresholdOff"].isNull()) { if (!actionJson["thresholdOff"].is<int64_t>()) return false; action.thresholdOff = actionJson["thresholdOff"].as<int64_t>(); }
                    action.timerTHRandom = actionJson["timerTHRandom"] | false;
                    action.timerTLRandom = actionJson["timerTLRandom"] | false;
                    action.timerRepeat = actionJson["timerRepeat"] | false;
                    action.timerRetrigger = actionJson["timerRetrigger"] | false;
                    action.virtualStart = actionJson["virtualStart"] | false;
                    action.stopwatchTimeBase = actionJson["stopwatchTimeBase"] | "seconds";
                    if ((action.type == ControlActionType::UpDownCounter || action.type == ControlActionType::HoursCounter || action.type == ControlActionType::ThresholdTrigger) &&
                        actionJson["resetInputIndex"].isNull()) action.resetInputIndex = 3;
                    if (action.type == ControlActionType::OnDelay || action.type == ControlActionType::OffDelay) { action.timerTHMs = action.type == ControlActionType::OnDelay ? action.timerTMs : 0; action.timerTLMs = action.type == ControlActionType::OffDelay ? action.timerTMs : 0; action.timerTMs = 0; action.type = ControlActionType::OnOffDelay; }

                }


            }


        }
    }
    // Bu aşamada yalnızca üst seviye alanları doğruluyoruz.
    formatVersion = version;
    name = std::move(parsedName);
    controlBlocks = std::move(parsedBlocks);
    analogInput = std::move(parsedAnalog);
    return true;
}

bool ControlProgram::validate(String &error) const
{
    error = "";
    if (formatVersion < 1 || formatVersion > 5) {
        error = "Unsupported program format";
        return false;
    }

    if (analogInput.configured && (formatVersion != 5 || !analogInput.valid())) {
        error = "Invalid analog input config"; return false;
    }
    std::vector<String> ruleIds;

    for (const auto &block : controlBlocks)
    {
        for (const auto &rule : block.groups)
        {
            if (rule.id.isEmpty())
            {
                error = "Empty rule ID";
                return false;
            }

            for (const auto &id : ruleIds)
            {
                if (id == rule.id)
                {
                    error = "Duplicate rule ID: " + rule.id;
                    return false;
                }
            }

            ruleIds.push_back(rule.id);

            if ((rule.conditions.empty() && rule.conditionGroups.empty()) || rule.actions.empty())
            {
                error = "Empty conditions/actions: " + rule.id;
                return false;
            }

            if (rule.onDelayMs < 0 || rule.offDelayMs < 0)
            {
                error = "Negative TON/TOF: " + rule.id;
                return false;
            }

            // Startup is a standalone rising-edge condition, never a physical input.
            bool startup = false, hasRtc = false, hasAnalog = false;
            size_t conditionCount = 0;
            auto validateConditions = [&](const std::vector<InputCondition>& conditions) {
                for (const auto &c : conditions) {
                    ++conditionCount;
                    if (c.inputIndex == 33) {
                        if (c.trigger != ConditionTrigger::RisingEdge) return false;
                        startup = true;
                    } else if (c.inputIndex == LYNRA_PLC_RTC_INPUT) {
                        if (formatVersion < 3 || (c.trigger != ConditionTrigger::HighLevel && c.trigger != ConditionTrigger::LowLevel) ||
                            !validRtcBinding(c.rtc)) return false;
                        hasRtc = true;
                    } else if (c.inputIndex == LYNRA_PLC_ANALOG_INPUT) {
                        if (formatVersion != 5 || !analogInput.valid() ||
                            c.trigger != ConditionTrigger::HighLevel || !c.expectedState ||
                            c.analog.channel != 1 || !lynra_analog_binding_valid(&c.analog)) return false;
                        hasAnalog = true;
                    } else if (!ProgramSignal::source(formatVersion, c.inputIndex)) return false;
                }
                return true;
            };
            if (!validateConditions(rule.conditions)) {
                error = "Invalid input: " + rule.id; return false;
            }
            for (const auto &sub : rule.conditionGroups) {
                if (sub.conditions.empty() || !validateConditions(sub.conditions)) {
                    error = "Invalid subgroup input: " + rule.id; return false;
                }
            }
            if (startup) {
                if (conditionCount != 1 || rule.logicOperator != LogicOperator::And ||
                    !rule.conditionOperators.empty() || !rule.groupOperators.empty() ||
                    (!rule.conditionGroups.empty() &&
                     (rule.conditionGroups.size() != 1 ||
                      rule.conditionGroups[0].logicOperator != LogicOperator::And ||
                      !rule.conditionGroups[0].conditionOperators.empty()))) {
                    error = "Invalid startup condition: " + rule.id; return false;
                }
                for (const auto &a : rule.actions) {
                    using A = ControlActionType;
                    if (a.type != A::SetOutput && a.type != A::SetLatch &&
                        a.type != A::ResetLatch && a.type != A::ToggleOutput &&
                        a.type != A::Delay) {
                        error = "Startup cannot use predefined functions: " + rule.id;
                        return false;
                    }
                }
            }
            if ((hasRtc || hasAnalog) && !rule.conditions.empty() && !rule.conditionGroups.empty()) {
                error = "Ambiguous RTC/analog condition groups: " + rule.id; return false;
            }
            for (const auto &action : rule.actions)
            {
                using A = ControlActionType;
                if ((hasRtc || hasAnalog) && (action.virtualStart || action.type == A::UpDownCounter ||
                    action.type == A::HoursCounter || action.type == A::ThresholdTrigger)) {
                    error = "RTC/analog rule cannot use counter/virtual start: " + rule.id;
                    return false;
                }
                if (action.type != ControlActionType::Delay &&
                    !ProgramSignal::target(formatVersion, action.outputIndex))
                {
                    error = "Invalid output: " + rule.id;
                    return false;
                }

                const bool resetUsed = action.type == A::OnOffDelay ||
                    action.type == A::UpDownCounter || action.type == A::HoursCounter ||
                    action.type == A::StopwatchTimer ||
                    (action.type == A::EdgeWipingRelay && action.timerRepeat);
                if ((resetUsed && !ProgramSignal::source(formatVersion, action.resetInputIndex, true)) ||
                    (action.type == A::UpDownCounter &&
                     (!ProgramSignal::source(formatVersion, action.counterInputIndex) ||
                      !ProgramSignal::source(formatVersion, action.directionInputIndex, true))) ||
                    (action.type == A::HoursCounter &&
                     (!ProgramSignal::source(formatVersion, action.hoursEnableInputIndex) ||
                      !ProgramSignal::source(formatVersion, action.hoursResetAllInputIndex, true))) ||
                    (action.type == A::ThresholdTrigger &&
                     !ProgramSignal::source(formatVersion, action.thresholdInputIndex))) {
                    error = "Invalid function source: " + rule.id;
                    return false;
                }

                if (action.type == ControlActionType::Delay &&
                    action.durationMs < 0)
                {
                    error = "Invalid DELAY: " + rule.id;
                    return false;
                }

                if (action.type == ControlActionType::BlinkOutput &&
                    (action.durationMs <= 0 ||
                     action.offDurationMs <= 0))
                {
                    error = "Invalid BLINK: " + rule.id;
                    return false;
                }
            }
        }
    }

    return true;
}
