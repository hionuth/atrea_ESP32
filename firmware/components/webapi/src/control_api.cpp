// SPDX-License-Identifier: Apache-2.0
//
// Control routes (M4, docs/06-web-api-and-ui.md): power, mode, control source, filter and alarm
// reset, job status, audit log. Requests are checked against the latest unit state with the same
// WritePolicy the unit task applies again before writing (ADR-0006).
#include <charconv>
#include <string_view>

#include "api_internal.hpp"
#include "atrea/webapi/api.hpp"
#include "cJSON.h"

namespace atrea::webapi {
namespace {

using detail::finish;
using detail::problem;

constexpr std::string_view kUnitsPrefix = "/api/units/";
constexpr std::string_view kJobsPrefix = "/api/jobs/";

struct ControlPath {
  std::size_t unitIndex = 0;
  std::string_view action;
};

// "/api/units/2/power" -> {1, "power"}
std::optional<ControlPath> parseControlPath(std::string_view path) {
  if (path.substr(0, kUnitsPrefix.size()) != kUnitsPrefix) {
    return std::nullopt;
  }
  const std::string_view rest = path.substr(kUnitsPrefix.size());
  if (rest.size() < 3 || rest[0] < '1' || rest[0] > '9' || rest[1] != '/') {
    return std::nullopt;
  }
  return ControlPath{static_cast<std::size_t>(rest[0] - '1'), rest.substr(2)};
}

std::optional<rd5::Mode> modeFromName(std::string_view name) {
  for (uint16_t m = 0; m <= 7; ++m) {
    const auto mode = rd5::toMode(m);
    if (mode && name == rd5::toString(*mode)) {
      return mode;
    }
  }
  return std::nullopt;
}

// Optional "duration_min" of a power or mode change (M5). nullopt = invalid; 0 = not given.
std::optional<uint16_t> durationOf(const cJSON* root) {
  const cJSON* d = cJSON_GetObjectItemCaseSensitive(root, "duration_min");
  if (d == nullptr) {
    return uint16_t{0};
  }
  if (cJSON_IsNumber(d) == 0 || d->valuedouble < 1 || d->valuedouble > policy::kMaxOverrideMin ||
      d->valuedouble != static_cast<double>(d->valueint)) {
    return std::nullopt;
  }
  return static_cast<uint16_t>(d->valueint);
}

std::optional<policy::ControlRequest> parsePower(const cJSON* root) {
  const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, "value");
  if (cJSON_IsNumber(v) == 0 || v->valuedouble < 0 || v->valuedouble > 65535 ||
      v->valuedouble != static_cast<double>(v->valueint)) {
    return std::nullopt;
  }
  const auto duration = durationOf(root);
  if (!duration) {
    return std::nullopt;
  }
  return policy::ControlRequest{policy::Action::kSetPower, static_cast<uint16_t>(v->valueint),
                                policy::Parameter::kPower, *duration};
}

std::optional<policy::ControlRequest> parseMode(const cJSON* root) {
  const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, "value");
  if (cJSON_IsString(v) == 0 || v->valuestring == nullptr) {
    return std::nullopt;
  }
  const auto mode = modeFromName(v->valuestring);
  if (!mode) {
    return std::nullopt;
  }
  const auto duration = durationOf(root);
  if (!duration) {
    return std::nullopt;
  }
  return policy::ControlRequest{policy::Action::kSetMode, static_cast<uint16_t>(*mode),
                                policy::Parameter::kPower, *duration};
}

std::optional<policy::ControlRequest> parseSource(const cJSON* root) {
  const cJSON* p = cJSON_GetObjectItemCaseSensitive(root, "parameter");
  const cJSON* s = cJSON_GetObjectItemCaseSensitive(root, "source");
  if (cJSON_IsString(p) == 0 || cJSON_IsString(s) == 0 || p->valuestring == nullptr ||
      s->valuestring == nullptr) {
    return std::nullopt;
  }
  const std::string_view param = p->valuestring;
  const std::string_view source = s->valuestring;
  if ((param != "power" && param != "mode") || (source != "manual" && source != "schedule")) {
    return std::nullopt;
  }
  return policy::ControlRequest{
      policy::Action::kSetSource, static_cast<uint16_t>(source == "manual" ? 0 : 1),
      param == "power" ? policy::Parameter::kPower : policy::Parameter::kMode};
}

// Reads the JSON body of a control request. nullopt = malformed.
std::optional<policy::ControlRequest> parseRequest(std::string_view action, std::string_view body) {
  if (action == "filter-reset" || action == "alarm-reset") {
    return policy::ControlRequest{
        action == "filter-reset" ? policy::Action::kResetFilter : policy::Action::kResetAlarms, 0,
        policy::Parameter::kPower};
  }
  if (jsonNestingDepth(body) > kMaxJsonDepth) {
    return std::nullopt;
  }
  cJSON* root = cJSON_ParseWithLength(body.data(), body.size());
  std::optional<policy::ControlRequest> result;
  if (action == "power") {
    result = parsePower(root);
  } else if (action == "mode") {
    result = parseMode(root);
  } else if (action == "control-source") {
    result = parseSource(root);
  }
  cJSON_Delete(root);
  return result;
}

const char* expectedBody(std::string_view action) {
  if (action == "power") {
    return R"(expected {"value": number, "duration_min"?: 1-720})";
  }
  if (action == "mode") {
    return R"(expected {"value": mode name, "duration_min"?: 1-720})";
  }
  return R"(expected {"parameter": "power"|"mode", "source": "manual"|"schedule"})";
}

int statusFor(policy::Verdict v) {
  switch (v) {
    case policy::Verdict::kPowerOutOfRange:
    case policy::Verdict::kModeUnavailable:
    case policy::Verdict::kSourceInvalid:
    case policy::Verdict::kPowerReadOnly:
      return 400;
    default:
      return 409;  // depends on the unit's current state or the settings
  }
}

void writeJob(JsonWriter& json, const policy::JobStatus& j) {
  json.beginObject().key("id").number(j.id).key("state").string(policy::toString(j.state));
  json.key("action").string(policy::toString(j.request.action));
  json.key("value").number(j.request.value).key("previous").number(j.previous);
  json.key("reason").string(j.reason).key("user").string(j.user.data()).endObject();
}

}  // namespace

bool Api::controlRoute(const Request& req, std::string_view path, const SessionInfo& session,
                       Response& res) {
  if (path == "/api/schedule") {
    scheduleRoute(req, session, res);
    return true;
  }
  if (path.substr(0, kJobsPrefix.size()) == kJobsPrefix) {
    if (req.method != Method::kGet) {
      problem(res, 405, "Method not allowed");
    } else {
      jobRoute(path, res);
    }
    return true;
  }
  if (path == "/api/audit") {
    if (session.role != Role::kAdmin) {
      problem(res, 403, "Admin role required");
    } else if (req.method != Method::kGet) {
      problem(res, 405, "Method not allowed");
    } else {
      auditRoute(res);
    }
    return true;
  }
  const auto target = parseControlPath(path);
  if (!target) {
    return false;  // /api/units/{id} and the other read-only routes
  }
  const std::string_view a = target->action;
  const bool known = a == "power" || a == "mode" || a == "control-source" || a == "filter-reset" ||
                     a == "alarm-reset";
  if (!known) {
    problem(res, 404, "Not found");
    return true;
  }
  if (session.role != Role::kAdmin) {
    problem(res, 403, "Admin role required");
    return true;
  }
  if (req.method != Method::kPost) {
    problem(res, 405, "Method not allowed");
    return true;
  }
  if (control_ == nullptr) {
    problem(res, 503, "Control unavailable");
    return true;
  }
  if (target->unitIndex >= data_->unitCount() || !data_->unit(target->unitIndex).enabled) {
    problem(res, 404, "No such unit");
    return true;
  }
  const auto request = parseRequest(a, req.body);
  if (!request) {
    problem(res, 400, "Invalid request", expectedBody(a));
    return true;
  }
  submitControl(target->unitIndex, *request, session, res);
  return true;
}

void Api::submitControl(std::size_t unitIndex, const policy::ControlRequest& request,
                        const SessionInfo& session, Response& res) {
  const UnitView view = data_->unit(unitIndex);
  const policy::Verdict v =
      policy::check(request, {&view.state, view.nowMs, view.controlEnabled, nullptr});
  if (v == policy::Verdict::kNoOp) {
    JsonWriter json(res.body, res.capacity);
    json.beginObject().key("job_id").null().key("state").string("succeeded");
    json.key("reason").string(policy::toString(v)).endObject();
    finish(res, json);
    return;
  }
  if (v != policy::Verdict::kAllowed) {
    problem(res, statusFor(v), "Change refused", policy::toString(v));
    return;
  }
  if (view.controllerSchedule && request.action == policy::Action::kSetSource) {
    problem(res, 409, "Change refused",
            "this controller runs the unit's schedule; to hand it back to the unit's own "
            "programme, change Settings -> Schedule");
    return;
  }
  if (request.durationMin > 0 && !view.controllerSchedule) {
    // Mode B: a timed change ends by handing back to the schedule, so it needs the schedule in
    // charge. (In Mode A the units are on Manual and the controller re-applies its programme.)
    const auto param = request.action == policy::Action::kSetMode ? 1U : 0U;
    if (view.state.control.sources.at(param) == rd5::ControlSource::kManual) {
      problem(res, 409, "Change refused",
              "a timed change needs the setting on the unit's schedule; switch it to Schedule "
              "first, or leave the duration out");
      return;
    }
  }
  uint32_t jobId = 0;
  if (control_->submit(unitIndex, request, session.user.data(), jobId) ==
      ControlHandler::Submit::kBusy) {
    problem(res, 409, "Another change is in progress",
            "Wait until the current change on this unit has finished.");
    return;
  }
  res.status = 202;
  JsonWriter json(res.body, res.capacity);
  json.beginObject().key("job_id").number(jobId).endObject();
  finish(res, json);
}

void Api::jobRoute(std::string_view path, Response& res) {
  if (control_ == nullptr) {
    problem(res, 503, "Control unavailable");
    return;
  }
  const std::string_view idText = path.substr(kJobsPrefix.size());
  uint32_t id = 0;
  const auto [ptr, ec] = std::from_chars(idText.data(), idText.data() + idText.size(), id);
  if (ec != std::errc{} || ptr != idText.data() + idText.size()) {
    problem(res, 404, "Not found");
    return;
  }
  const auto job = control_->job(id);
  if (!job) {
    problem(res, 404, "No such job", "Jobs are kept until the unit's next change.");
    return;
  }
  JsonWriter json(res.body, res.capacity);
  writeJob(json, *job);
  finish(res, json);
}

void Api::auditRoute(Response& res) {
  if (control_ == nullptr) {
    problem(res, 503, "Control unavailable");
    return;
  }
  std::array<policy::AuditEntry, 32> entries{};  // the newest; all fit one 8 KB reply
  const std::size_t n = control_->audit(entries.data(), entries.size());
  JsonWriter json(res.body, res.capacity);
  json.beginObject().key("entries").beginArray();
  for (std::size_t i = 0; i < n; ++i) {
    const policy::AuditEntry& e = entries.at(i);
    json.beginObject().key("time");
    if (e.epochS != 0) {
      json.number(e.epochS);
    } else {
      json.null();
    }
    json.key("uptime_s").number(e.uptimeS).key("user").string(e.user.data());
    json.key("unit").number(e.unit);
    json.key("action").string(policy::toString(static_cast<policy::Action>(e.action)));
    if (static_cast<policy::Action>(e.action) == policy::Action::kSetSource) {
      json.key("parameter").string(e.parameter == 0 ? "power" : "mode");
    }
    json.key("value").number(e.value).key("previous").number(e.previous);
    json.key("result").string(policy::toString(static_cast<policy::JobState>(e.result)));
    json.endObject();
  }
  json.endArray().endObject();
  finish(res, json);
}

}  // namespace atrea::webapi
