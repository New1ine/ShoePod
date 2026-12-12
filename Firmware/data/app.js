"use strict";

const byId = id => document.getElementById(id);
const names = { fan: "风扇", heater: "加热", ionizer: "负离子", uv: "紫外灯" };
const levels = { off: "已停止", low: "低挡", medium: "中挡", high: "高挡" };
const phases = { drying: "烘干除湿中" };
const events = {
  door_open: "柜门已打开", door_closed: "柜门已关闭",
  dry_start: "烘干开始", dry_stop: "烘干结束", vent_start: "换气开始", vent_stop: "换气结束",
  mode_auto: "进入自动模式", mode_manual: "进入手动模式",
  fan_on: "风扇启动", fan_off: "风扇停止", heater_on: "加热启动", heater_off: "加热停止",
  ionizer_on: "负离子启动", ionizer_off: "负离子停止", uv_on: "紫外灯启动", uv_off: "紫外灯停止"
};
const metrics = {
  temp: { title: "温度", unit: "°C", color: "#176357", index: 1, decimals: 1, padding: 1 },
  humidity: { title: "湿度", unit: "%RH", color: "#205f99", index: 2, decimals: 1, padding: 2 },
  tvoc: { title: "TVOC", unit: "ppb", color: "#81528d", index: 3, decimals: 0, padding: 10 }
};
const ruleKeys = ["humidityOn", "humidityOff", "tvocOn", "tvocOff"];
const secondsPerDay = 86400;
const historyDetailSpan = 30 * 60;
const historyMinimumSpan = 10 * 60;
const exactTime = new Intl.DateTimeFormat("zh-CN", { hour: "2-digit", minute: "2-digit", second: "2-digit", hourCycle: "h23" });
const shortTime = new Intl.DateTimeFormat("zh-CN", { hour: "2-digit", minute: "2-digit", hourCycle: "h23" });
const dateTime = new Intl.DateTimeFormat("zh-CN", { month: "2-digit", day: "2-digit", hour: "2-digit", minute: "2-digit", hourCycle: "h23" });
const formatDate = (format, seconds) => format.format(seconds * 1000);

const status = { data: null, freshAt: 0, countdownAt: 0, connection: "waiting", pending: false };
const ruleState = { data: null, loading: false, refreshAfterFailure: false };
const history = {
  data: null, loading: false, error: false, metric: "temp", range: "auto", zoomTime: null,
  sampleTime: null, event: null, geometry: null, pointer: null
};
const cards = new Map();
let currentPage = "";
let queue = Promise.resolve();
let mutationPending = false;
let timerForm = null;
let noticeTimeout;

class RequestError extends Error {
  constructor(message, disconnected) {
    super(message);
    this.disconnected = disconnected;
  }
}

async function fetchJson(path, body) {
  const controller = new AbortController();
  const timeout = setTimeout(() => controller.abort(), 8000);
  const options = { cache: "no-store", signal: controller.signal };
  if (body) {
    options.method = "POST";
    options.headers = { "X-ShoePod-Request": "1" };
    options.body = new URLSearchParams(body);
  }
  try {
    const response = await fetch(path, options);
    const data = await response.json();
    if (!response.ok) {
      throw new RequestError(typeof data?.error === "string" ? data.error : `请求失败（${response.status}）`, false);
    }
    return data;
  } catch (error) {
    if (error instanceof RequestError) throw error;
    throw new RequestError(error.name === "AbortError" ? "设备响应超时" : "无法读取 ESP32 的响应", true);
  } finally {
    clearTimeout(timeout);
  }
}

function request(path, body) {
  const pending = queue.then(() => fetchJson(path, body));
  queue = pending.catch(() => {});
  return pending;
}

function writeText(element, text) {
  if (element.textContent !== text) element.textContent = text;
}

function valueText(number, decimals) {
  return Number.isFinite(number) ? number.toFixed(decimals) : "—";
}

function durationText(seconds) {
  const minutes = Math.floor(seconds / 60);
  const rest = seconds % 60;
  return minutes ? `${minutes} 分 ${String(rest).padStart(2, "0")} 秒` : `${rest} 秒`;
}

function remaining(device) {
  const elapsed = Math.floor((performance.now() - status.countdownAt) / 1000);
  return Math.max(0, (status.data?.timers[device] ?? 0) - elapsed);
}

function showMessage(element, message, error = false) {
  writeText(element, message);
  element.dataset.error = String(error);
}

function notify(message, error = false) {
  const notice = byId("notice");
  notice.hidden = false;
  showMessage(notice, message, error);
  clearTimeout(noticeTimeout);
  noticeTimeout = setTimeout(() => { notice.hidden = true; }, error ? 8000 : 3500);
}

function quickToggle(device, view) {
  const data = status.data;
  if (!data) return;
  const timed = data.mode !== "auto" && (data.timers[device] ?? 0) > 0;
  if (timed) {
    sendControl("/api/manual", { device, action: "stop" }, `${names[device]}已停止`);
    return;
  }
  const limit = data.limits[device] ?? 0;
  if (!limit) return;
  const fields = { device, action: "start", seconds: limit };
  if (device === "fan") fields.level = view.level.value;
  sendControl("/api/manual", fields, `${names[device]}已开启`);
}

function makeDeviceCards() {
  const template = byId("device-template");
  for (const [device, name] of Object.entries(names)) {
    const card = template.content.firstElementChild.cloneNode(true);
    const view = {
      state: card.querySelector(".device-state"),
      runtime: card.querySelector(".device-runtime"),
      level: card.querySelector(".device-level"),
      toggle: card.querySelector(".device-toggle"),
      timer: card.querySelector(".device-timer")
    };
    card.querySelector("h3").textContent = name;
    if (device === "fan") view.level.hidden = false;
    view.toggle.setAttribute("aria-label", `开关${name}`);
    view.timer.setAttribute("aria-label", `${name}定时设置`);
    view.toggle.addEventListener("click", () => quickToggle(device, view));
    view.timer.addEventListener("click", () => {
      const data = status.data;
      const timed = data && data.mode !== "auto" && (data.timers[device] ?? 0) > 0;
      if (device === "fan" && !timed) byId("timer-level").value = view.level.value;
      openTimer(device, timed ? "adjust" : "start");
    });
    byId("devices").append(card);
    cards.set(device, view);
  }
}

function renderAlarms(data) {
  const banner = byId("alarm-banner");
  const list = byId("alarm-list");
  const items = [];
  if (data.alarms?.overTemp) items.push("温度过高（≥38°C），已关闭加热并启动高档散热");
  if (data.alarms?.highTvoc) items.push("TVOC 异味超标，已启动中档换气与负离子净化");
  if (data.alarms?.highHumidity) items.push("柜内湿度偏高，建议保持烘干除湿");
  if (!data.doorClosed) items.push("柜门未关闭，紫外灯已安全锁定");
  if (data.tempC === null) items.push("温湿度传感器（AHT30）无数据");
  if (data.tvoc === null && !data.agsWarming) items.push("异味传感器（AGS10）无数据");
  banner.hidden = items.length === 0;
  if (items.length) {
    list.replaceChildren(...items.map(text => {
      const li = document.createElement("li");
      li.textContent = text;
      return li;
    }));
  }
}

function renderStatus() {
  const online = status.connection === "online";
  const labels = { online: "设备在线", offline: "设备离线", waiting: "正在连接" };
  byId("connection").dataset.state = status.connection;
  writeText(byId("connection-label"), labels[status.connection]);
  writeText(byId("last-update"), status.freshAt ? `更新于 ${exactTime.format(status.freshAt)}` : "等待状态更新");
  const data = status.data;
  const automatic = data?.mode === "auto";
  const enabled = online && !mutationPending;
  byId("manual-mode").disabled = !enabled || !automatic;
  byId("auto-mode").disabled = !enabled || automatic;
  if (data) {
    writeText(byId("mode-badge"), automatic ? "自动模式" : "手动模式");
    const door = data.doorClosed ? "柜门已关闭" : "柜门已打开";
    const task = automatic ? phases[data.dryPhase] : null;
    const running = Object.keys(names).filter(device => outputOn(data, device));
    let headline = "待机中";
    if (automatic && data.cooling) headline = "高温散热中";
    else if (automatic && data.venting) headline = "异味换气中";
    else if (task) headline = task;
    else if (!automatic && running.length) headline = "手动运行中";
    else if (running.length) headline = "自动任务运行中";
    writeText(byId("task-label"), headline);
    const activeTags = [];
    if (automatic && data.cooling) activeTags.push("高温散热");
    if (automatic && data.venting) activeTags.push("异味净化");
    if (task) activeTags.push("烘干除湿");
    const extraTags = activeTags.length > 1 ? ` · ${activeTags.join(" + ")}` : "";
    const extra = online ? extraTags : " · 显示最后一次状态";
    writeText(byId("task-detail"), door + extra);
    renderAlarms(data);
    writeText(byId("temp-reading"), valueText(data.tempC, 1));
    writeText(byId("humidity-reading"), valueText(data.humidity, 1));
    const warming = Boolean(data.agsWarming && data.tvoc === null);
    writeText(byId("tvoc-reading"), warming ? "预热中" : valueText(data.tvoc, 0));
    byId("tvoc-reading").dataset.warming = String(warming);
    byId("tvoc-unit").hidden = warming;
    writeText(byId("door-reading"), data.doorClosed ? "已关闭" : "已打开");
    byId("door-reading").dataset.open = String(!data.doorClosed);
  } else if (!online && status.connection === "offline") {
    writeText(byId("task-label"), "暂时无法连接鞋柜");
    writeText(byId("task-detail"), "连接恢复后会自动更新。");
  }
  for (const [device, view] of cards) {
    const active = data && outputOn(data, device);
    const limit = data?.limits[device] ?? 0;
    const timed = !automatic && (data?.timers[device] ?? 0) > 0;
    const canAdjust = (data?.adjustLimits?.[device] ?? limit) > 0;
    const name = device === "fan" ? levels[data?.outputs.fan] : active ? "运行中" : "已停止";
    writeText(view.state, !data ? "—" : active ? name : limit ? "已停止" : "未启用");
    view.state.dataset.active = String(Boolean(active));
    if (device === "fan") {
      view.level.disabled = !enabled || timed;
    }
    writeText(view.toggle, timed ? "停止" : "开启");
    view.toggle.classList.toggle("stop", timed);
    view.toggle.classList.toggle("primary", !timed);
    view.toggle.disabled = !enabled || (!timed && (!limit || (device === "uv" && !data?.doorClosed)));
    writeText(view.timer, timed ? "调时" : "定时");
    view.timer.disabled = !enabled || (timed ? (!canAdjust || !remaining(device)) : (!limit || (device === "uv" && !data?.doorClosed)));
    let detail = data?.notices?.[device] ?? "";
    if (timed && online) detail = remaining(device) ? `剩余 ${durationText(remaining(device))}` : "等待设备确认停止";
    else if (timed) detail = "倒计时等待重新连接";
    else if (!detail && device === "uv" && limit && !data.doorClosed) detail = "开门联锁中";
    else if (!detail && automatic && active) detail = "自动任务控制中";
    else if (!detail && !automatic && active) detail = "设备联动运行中";
    writeText(view.runtime, detail);
  }
  updateRulesAvailability();
  updateTimerAvailability();
}

function outputOn(data, device) {
  return device === "fan" ? data.outputs.fan !== "off" : data.outputs[device];
}

function receiveStatus(data) {
  if (!data?.online || !data.outputs || !data.timers || !data.limits) {
    throw new RequestError("设备返回的状态不完整", true);
  }
  status.data = data;
  status.connection = "online";
  status.freshAt = Date.now();
  status.countdownAt = performance.now();
  renderStatus();
}

async function loadStatus() {
  if (status.pending || mutationPending) return;
  status.pending = true;
  try {
    const wasOffline = status.connection !== "online";
    receiveStatus(await request("/api/status"));
    if (wasOffline && currentPage === "rules" && (!ruleState.data || ruleState.refreshAfterFailure)) loadRules();
    if (wasOffline && currentPage === "history" && !history.data) loadHistory();
  } catch {
    status.connection = "offline";
    renderStatus();
  } finally {
    status.pending = false;
  }
}

async function mutate(path, fields) {
  if (mutationPending) throw new RequestError("正在处理上一项操作", false);
  if (status.connection !== "online") throw new RequestError("设备离线，请重新连接", false);
  mutationPending = true;
  renderStatus();
  try {
    const data = await request(path, fields);
    if (path !== "/api/rules") receiveStatus(data);
    return data;
  } catch (error) {
    if (error.disconnected) status.connection = "offline";
    throw error;
  } finally {
    mutationPending = false;
    renderStatus();
  }
}

async function sendControl(path, fields, message) {
  try {
    await mutate(path, fields);
    notify(message);
  } catch (error) {
    notify(error.message, true);
    if (!error.disconnected) loadStatus();
  }
}

function timerLimit(device, action) {
  const data = status.data;
  if (action === "start") return data.limits[device];
  if (!remaining(device)) return 0;
  const elapsed = Math.floor((performance.now() - status.countdownAt) / 1000);
  return Math.max(0, data.adjustLimits ? data.adjustLimits[device] - elapsed : data.limits[device]);
}

function updateTimerAvailability() {
  if (!timerForm) return;
  const { device, action } = timerForm;
  const limit = timerLimit(device, action);
  const autoHint = status.data.mode === "auto" && action === "start" ? "启动后将切换到手动模式。" : "";
  const help = action === "start" ? "最长可运行" : "最多可设置剩余";
  writeText(byId("timer-help"), limit ? `${help} ${durationText(limit)}。${autoHint}` : "当前任务无法调整时间。");
  byId("timer-submit").disabled = mutationPending || status.connection !== "online" || !limit;
  byId("timer-cancel").disabled = mutationPending;
  byId("timer-minutes").max = String(Math.floor(limit / 60));
}

function openTimer(device, action) {
  timerForm = { device, action };
  const dialog = byId("timer-dialog");
  const limit = timerLimit(device, action);
  const suggested = action === "adjust" ? Math.min(limit, remaining(device)) : Math.min(limit, 300);
  writeText(byId("timer-title"), action === "start" ? `启动${names[device]}` : `调整${names[device]}剩余时间`);
  byId("fan-field").hidden = action !== "start" || device !== "fan";
  byId("timer-minutes").value = String(Math.floor(suggested / 60));
  byId("timer-seconds").value = String(suggested % 60);
  showMessage(byId("timer-feedback"), "");
  updateTimerAvailability();
  dialog.showModal();
}

async function submitTimer(event) {
  event.preventDefault();
  if (!timerForm) return;
  const { device, action } = timerForm;
  const seconds = byId("timer-minutes").valueAsNumber * 60 + byId("timer-seconds").valueAsNumber;
  if (!Number.isInteger(seconds) || seconds < 1 || seconds > timerLimit(device, action)) {
    showMessage(byId("timer-feedback"), "请输入当前允许范围内的时长。", true);
    return;
  }
  const fields = { device, action, seconds };
  if (device === "fan" && action === "start") fields.level = byId("timer-level").value;
  try {
    await mutate("/api/manual", fields);
    byId("timer-dialog").close();
    notify(action === "start" ? `${names[device]}已启动` : `${names[device]}剩余时间已更新`);
  } catch (error) {
    showMessage(byId("timer-feedback"), error.message, true);
    if (!error.disconnected) loadStatus();
  }
}

function updateRulesAvailability() {
  const disabled = !ruleState.data || ruleState.loading || mutationPending || status.connection !== "online";
  for (const id of ["humidity-fields", "tvoc-fields", "save-rules", "reset-rules"]) byId(id).disabled = disabled;
}

function receiveRules(data) {
  if (!data || !ruleKeys.every(key => Number.isFinite(data[key]))) throw new Error("设备返回的阈值不完整");
  ruleState.data = data;
  for (const key of ruleKeys) {
    const unit = key.startsWith("humidity") ? "%RH" : "ppb";
    byId("rules-form").elements.namedItem(key).value = data[key];
    writeText(byId(`current-${key}`), `生效值 ${data[key]} ${unit}`);
  }
}

async function loadRules() {
  if (ruleState.loading) return;
  ruleState.loading = true;
  byId("retry-rules").hidden = true;
  const feedback = byId("rules-feedback");
  showMessage(feedback, "正在读取当前阈值…");
  updateRulesAvailability();
  try {
    receiveRules(await request("/api/rules"));
    ruleState.refreshAfterFailure = false;
    showMessage(feedback, "已读取设备当前阈值");
  } catch (error) {
    ruleState.refreshAfterFailure = true;
    byId("retry-rules").hidden = false;
    showMessage(feedback, error.message, true);
  } finally {
    ruleState.loading = false;
    updateRulesAvailability();
  }
}

async function saveRules(reset) {
  const feedback = byId("rules-feedback");
  const fields = reset ? { reset: 1 } : readRuleFields();
  if (!reset && (fields.humidityOn <= fields.humidityOff || fields.tvocOn <= fields.tvocOff)) {
    showMessage(feedback, "湿度和 TVOC 的启动阈值均须高于对应停止阈值。", true);
    return;
  }
  try {
    receiveRules(await mutate("/api/rules", fields));
    showMessage(feedback, reset ? "已恢复默认阈值" : "阈值已保存到 ESP32");
  } catch (error) {
    showMessage(feedback, error.message, true);
  }
}

function readRuleFields() {
  const inputs = byId("rules-form").elements;
  return Object.fromEntries(ruleKeys.map(key => [key, inputs.namedItem(key).valueAsNumber]));
}

function markRuleDraft() {
  if (!ruleState.data) return;
  const fields = readRuleFields();
  const changed = ruleKeys.some(key => fields[key] !== ruleState.data[key]);
  showMessage(byId("rules-feedback"), changed ? "有未保存的修改" : "");
}

function parseHistory(data) {
  if (!data || !Number.isFinite(data.now) || !Array.isArray(data.samples) || !Array.isArray(data.events)) {
    throw new Error("设备返回的历史记录不完整");
  }
  const start = data.now - secondsPerDay;
  const inWindow = row => Array.isArray(row) && Number.isFinite(row[0]) && row[0] >= start && row[0] <= data.now;
  const ordered = rows => rows.filter(inWindow).sort((a, b) => a[0] - b[0]);
  return {
    available: data.available !== false,
    now: data.now,
    start,
    interval: Number.isFinite(data.interval) && data.interval > 0 ? data.interval : 60,
    samples: data.now ? ordered(data.samples) : [],
    events: data.now ? ordered(data.events).filter(row => typeof row[1] === "string") : []
  };
}

async function loadHistory() {
  if (history.loading) return;
  const refresh = byId("reload-history");
  history.loading = true;
  refresh.disabled = true;
  try {
    const previousEvent = history.event;
    history.data = parseHistory(await request("/api/history"));
    history.error = false;
    history.event = previousEvent && (history.data.events.find(row => row[0] === previousEvent[0] && row[1] === previousEvent[1]) ?? null);
    renderEvents();
    renderHistory();
  } catch (error) {
    history.error = true;
    writeText(byId("chart-detail"), history.data ? "更新失败 · 显示上一次记录" : "无法读取历史记录");
    if (history.data) notify(error.message, true);
    else {
      writeText(byId("chart-empty"), `${error.message}，请重试。`);
      writeText(byId("event-empty"), "事件记录未加载");
    }
  } finally {
    history.loading = false;
    refresh.disabled = false;
  }
}

function renderEvents() {
  const list = byId("event-list");
  const rows = history.data.events;
  list.replaceChildren();
  writeText(byId("event-count"), rows.length ? `${rows.length} 条` : "");
  const empty = byId("event-empty");
  empty.hidden = rows.length > 0;
  const message = history.data.now ? "这个时段还没有事件。" : "设备校时后开始记录事件。";
  writeText(empty, history.data.available ? message : "设备历史存储不可用。");
  for (let index = rows.length - 1; index >= 0; index -= 1) {
    const row = rows[index];
    const item = document.createElement("li");
    const button = document.createElement("button");
    const label = document.createElement("span");
    const time = document.createElement("time");
    button.type = "button";
    button.setAttribute("aria-pressed", String(row === history.event));
    label.textContent = events[row[1]] ?? "设备事件";
    time.dateTime = new Date(row[0] * 1000).toISOString();
    time.textContent = formatDate(dateTime, row[0]);
    button.append(label, time);
    button.addEventListener("click", () => {
      const view = history.geometry;
      if (!view || row[0] < view.start || row[0] > view.end) setChartRange("detail", row[0]);
      selectEvent(row);
      byId("history-chart").scrollIntoView({ block: "nearest" });
    });
    item.append(button);
    list.append(item);
  }
}

function selectEvent(row, sampleTime = null) {
  if (history.event !== row) {
    const list = byId("event-list");
    const selectedIndex = history.data.events.length - history.data.events.indexOf(row) - 1;
    Array.from(list.children).forEach((item, index) => item.firstElementChild.setAttribute("aria-pressed", String(index === selectedIndex)));
  }
  history.event = row;
  history.sampleTime = sampleTime;
  renderHistory();
}

function setChartRange(range, zoomTime = history.event?.[0] ?? history.sampleTime) {
  history.range = range;
  history.zoomTime = zoomTime;
  for (const button of byId("chart-ranges").children) {
    button.setAttribute("aria-pressed", String(button.dataset.range === range));
  }
}

function chartWindow(data, readings) {
  const fullDay = { start: data.start, end: data.now };
  if (!data.now || history.range === "day" || (!data.samples.length && !data.events.length)) return fullDay;

  const rows = readings.length ? readings : (data.events.length ? data.events : data.samples);
  const first = rows[0][0];
  const last = rows.at(-1)[0];
  const padding = data.interval;
  const span = history.range === "detail" ? historyDetailSpan :
    Math.min(secondsPerDay, Math.max(historyMinimumSpan, last - first + 2 * padding));
  const preferredStart = history.range === "detail" ? (history.zoomTime ?? last) - span / 2 : first - padding;
  const start = Math.max(data.start, Math.min(preferredStart, data.now - span));
  return { start, end: start + span };
}

function exportCsv() {
  const samples = history.data?.samples;
  if (!samples?.length) return;
  const rows = ["时间,温度(°C),湿度(%RH),TVOC(ppb)"];
  for (const [ts, temp, hum, tvoc] of samples) {
    const t = new Date(ts * 1000).toLocaleString("zh-CN", { hour12: false }).replace(",", " ");
    rows.push(`${t},${Number.isFinite(temp) ? temp.toFixed(1) : ""},${Number.isFinite(hum) ? hum.toFixed(1) : ""},${Number.isFinite(tvoc) ? Math.round(tvoc) : ""}`);
  }
  const blob = new Blob(["\ufeff" + rows.join("\r\n")], { type: "text/csv;charset=utf-8" });
  const link = document.createElement("a");
  link.href = URL.createObjectURL(blob);
  link.download = "shoepod-history.csv";
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
}

function renderHistory() {
  const metric = metrics[history.metric];
  const data = history.data;
  writeText(byId("chart-title"), metric.title);
  writeText(byId("chart-unit"), metric.unit);
  byId("export-csv").disabled = !(data?.samples?.length > 0);
  if (!data) return;

  const readings = data.samples.filter(row => Number.isFinite(row[metric.index]));
  const { start, end } = chartWindow(data, readings);
  const inWindow = row => row[0] >= start && row[0] <= end;
  const records = data.samples.filter(inWindow);
  const samples = readings.filter(inWindow);
  const visibleEvents = data.events.filter(inWindow);
  const showPlot = samples.length > 0 || visibleEvents.length > 0;
  const synced = data.now > 0;
  const detail = `${formatDate(dateTime, start)} – ${formatDate(dateTime, end)}`;
  const state = !data.available ? "历史记录不可用" : synced ? detail : "设备时间未同步";
  writeText(byId("chart-detail"), history.error ? "更新失败 · 显示上一次记录" : state);
  byId("chart-ranges").hidden = !(data.samples.length || data.events.length);
  byId("chart-area").hidden = !showPlot;
  byId("chart-legend").hidden = !visibleEvents.length;
  byId("chart-empty").hidden = showPlot;
  const empty = synced ? "这个时段还没有有效的传感器记录。" : "设备校时后开始记录带时间的读数。";
  writeText(byId("chart-empty"), data.available ? empty : "设备历史存储不可用。");
  const selectedSample = samples.find(row => row[0] === history.sampleTime) ?? samples.at(-1);
  const event = visibleEvents.includes(history.event) ? history.event : null;
  byId("chart-summary").hidden = !showPlot;
  writeText(byId("chart-value"), event ? "—" : valueText(selectedSample?.[metric.index], metric.decimals));
  const singleSample = samples.length === 1 ? " · 仅 1 条读数" : "";
  const sampleLabel = selectedSample ? formatDate(dateTime, selectedSample[0]) + singleSample : "这个指标暂无有效读数";
  writeText(byId("chart-selected-time"), event ? `${formatDate(dateTime, event[0])} · ${events[event[1]] ?? "设备事件"}` : sampleLabel);
  if (showPlot) drawChart(metric, { start, end, records, samples, events: visibleEvents }, selectedSample, event);
  else history.geometry = null;
}

function chartRange(metric, samples) {
  let min = Infinity;
  let max = -Infinity;
  for (const row of samples) {
    const value = row[metric.index];
    min = Math.min(min, value);
    max = Math.max(max, value);
  }
  const middle = (max + min) / 2;
  const pad = Math.max((max - min) * .08, metric.padding);
  const halfSpan = (max - min) / 2 + pad;
  return Number.isFinite(middle) ? [middle - halfSpan, middle + halfSpan] : [0, 1];
}

function drawChart(metric, view, selectedSample, selectedEvent) {
  const { start, end, records, samples, events: visibleEvents } = view;
  const canvas = byId("history-chart");
  const width = canvas.clientWidth;
  const height = canvas.clientHeight;
  if (!width || !height) return;
  const scale = window.devicePixelRatio || 1;
  const pixelsWide = Math.round(width * scale);
  const pixelsHigh = Math.round(height * scale);
  if (canvas.width !== pixelsWide) canvas.width = pixelsWide;
  if (canvas.height !== pixelsHigh) canvas.height = pixelsHigh;
  const ctx = canvas.getContext("2d");
  if (!ctx) return;
  ctx.setTransform(scale, 0, 0, scale, 0, 0);
  ctx.clearRect(0, 0, width, height);

  const left = samples.length ? 48 : 10;
  const right = width - 10;
  const top = 14;
  const bottom = height - 28;
  const span = end - start;
  const x = time => left + ((time - start) / span) * (right - left);
  const [lower, upper] = chartRange(metric, samples);
  const y = value => bottom - ((value - lower) / (upper - lower)) * (bottom - top);
  history.geometry = { start, end, left, right, top, bottom, x, samples, events: visibleEvents };

  ctx.fillStyle = "#51696b";
  ctx.strokeStyle = "#e2ebe7";
  ctx.lineWidth = 1;
  ctx.font = "12px system-ui, sans-serif";
  ctx.textBaseline = "middle";
  for (let step = 0; step <= 4; step += 1) {
    const value = lower + (upper - lower) * step / 4;
    const gy = y(value);
    ctx.beginPath();
    ctx.moveTo(left, gy);
    ctx.lineTo(right, gy);
    ctx.stroke();
    if (samples.length) {
      ctx.textAlign = "right";
      ctx.fillText(value.toFixed(metric.decimals), left - 6, gy);
    }
  }
  const ticks = width < 400 ? 4 : 6;
  for (let index = 0; index <= ticks; index += 1) {
    const time = start + span * index / ticks;
    ctx.textAlign = index === 0 ? "left" : index === ticks ? "right" : "center";
    ctx.fillText(formatDate(shortTime, time), x(time), height - 9);
  }

  drawLine(ctx, metric, records, x, y);
  for (const row of visibleEvents) drawDot(ctx, x(row[0]), top, 3, "#ae661d");
  const chosen = selectedEvent ?? selectedSample;
  if (chosen) {
    ctx.strokeStyle = selectedEvent ? "#ae661d" : metric.color;
    ctx.setLineDash([3, 3]);
    ctx.beginPath();
    ctx.moveTo(x(chosen[0]), top);
    ctx.lineTo(x(chosen[0]), bottom);
    ctx.stroke();
    ctx.setLineDash([]);
    if (selectedEvent) drawDot(ctx, x(chosen[0]), top, 5, "#ae661d");
    else drawDot(ctx, x(chosen[0]), y(chosen[metric.index]), 4, metric.color);
  }
}

function drawLine(ctx, metric, records, x, y) {
  ctx.strokeStyle = metric.color;
  ctx.lineWidth = 2;
  ctx.lineJoin = "round";
  const maxGap = history.data.interval * 1.5;
  let segmentLength = 0;
  let last = null;
  function finishSegment() {
    if (segmentLength === 1) drawDot(ctx, x(last[0]), y(last[metric.index]), 2, metric.color);
    else if (segmentLength > 1) ctx.stroke();
    segmentLength = 0;
    last = null;
  }
  for (const row of records) {
    if (!Number.isFinite(row[metric.index])) {
      finishSegment();
      continue;
    }
    if (last && row[0] - last[0] > maxGap) finishSegment();
    const px = x(row[0]);
    const py = y(row[metric.index]);
    if (segmentLength) ctx.lineTo(px, py);
    else {
      ctx.beginPath();
      ctx.moveTo(px, py);
    }
    segmentLength += 1;
    last = row;
  }
  finishSegment();
}

function drawDot(ctx, x, y, radius, color) {
  ctx.fillStyle = color;
  ctx.beginPath();
  ctx.arc(x, y, radius, 0, Math.PI * 2);
  ctx.fill();
}

function selectSample(row) {
  if (history.event || history.sampleTime !== row[0]) selectEvent(null, row[0]);
}

function selectAtPointer(event, includeEvents) {
  const geometry = history.geometry;
  if (!geometry) return;
  const bounds = event.currentTarget.getBoundingClientRect();
  const pointerX = event.clientX - bounds.left;
  const pointerY = event.clientY - bounds.top;
  const distance = row => Math.abs(pointerX - geometry.x(row[0]));
  const nearest = rows => rows.reduce((best, row) => !best || distance(row) < distance(best) ? row : best, null);
  const marker = includeEvents && Math.abs(pointerY - geometry.top) < 13 && nearest(geometry.events);
  if (marker && distance(marker) < 10) selectEvent(marker);
  else {
    const sample = nearest(geometry.samples);
    if (sample) selectSample(sample);
  }
}

function startChartPointer(event) {
  if (!history.geometry || history.pointer || !event.isPrimary || event.button !== 0) return;
  event.currentTarget.setPointerCapture(event.pointerId);
  history.pointer = { id: event.pointerId, x: event.clientX, y: event.clientY, dragging: false };
}

function moveChartPointer(event) {
  const pointer = history.pointer;
  if (pointer?.id !== event.pointerId) return;
  if (!pointer.dragging) {
    const horizontal = Math.abs(event.clientX - pointer.x);
    const vertical = Math.abs(event.clientY - pointer.y);
    if (horizontal < 5 || (event.pointerType === "touch" && vertical > horizontal)) return;
    pointer.dragging = true;
  }
  selectAtPointer(event, false);
}

function endChartPointer(event) {
  const pointer = history.pointer;
  if (pointer?.id !== event.pointerId) return;
  history.pointer = null;
  if (event.type === "pointerup") selectAtPointer(event, !pointer.dragging);
}

function stepChart(event) {
  if (!history.geometry?.samples.length || !["ArrowLeft", "ArrowRight", "Home", "End"].includes(event.key)) return;
  event.preventDefault();
  const { samples } = history.geometry;
  const selected = samples.findIndex(row => row[0] === history.sampleTime);
  const previous = selected < 0 ? samples.length - 1 : selected;
  const adjacent = event.key === "ArrowLeft" ? previous - 1 : previous + 1;
  const next = event.key === "Home" ? 0 : event.key === "End" ? samples.length - 1 : adjacent;
  selectSample(samples[Math.min(samples.length - 1, Math.max(0, next))]);
}

function showPage() {
  const links = document.querySelectorAll("[data-page]");
  const fromHash = location.hash.slice(1);
  const page = ["overview", "history", "rules"].includes(fromHash) ? fromHash : "overview";
  if (currentPage === page) return;
  currentPage = page;
  for (const link of links) {
    const active = link.dataset.page === page;
    byId(link.dataset.page).hidden = !active;
    if (active) link.setAttribute("aria-current", "page");
    else link.removeAttribute("aria-current");
  }
  window.scrollTo(0, 0);
  if (page === "rules") loadRules();
  if (page === "history") {
    renderHistory();
    loadHistory();
  }
}

function setup() {
  makeDeviceCards();
  byId("manual-mode").addEventListener("click", () => sendControl("/api/mode", { mode: "manual" }, "已切换到手动模式"));
  byId("auto-mode").addEventListener("click", () => sendControl("/api/mode", { mode: "auto" }, "已恢复自动模式"));
  byId("timer-form").addEventListener("submit", submitTimer);
  byId("timer-cancel").addEventListener("click", () => byId("timer-dialog").close());
  byId("timer-dialog").addEventListener("cancel", event => { if (mutationPending) event.preventDefault(); });
  byId("timer-dialog").addEventListener("close", () => { timerForm = null; });
  byId("rules-form").addEventListener("submit", event => { event.preventDefault(); saveRules(false); });
  byId("rules-form").addEventListener("input", markRuleDraft);
  byId("retry-rules").addEventListener("click", loadRules);
  byId("reset-rules").addEventListener("click", () => {
    if (window.confirm("恢复固件默认阈值？")) saveRules(true);
  });
  byId("reload-history").addEventListener("click", loadHistory);
  byId("export-csv").addEventListener("click", exportCsv);
  byId("chart-metrics").addEventListener("click", event => {
    const key = event.target.dataset.metric;
    if (!metrics[key]) return;
    history.metric = key;
    for (const button of byId("chart-metrics").children) button.setAttribute("aria-pressed", String(button.dataset.metric === key));
    renderHistory();
  });
  byId("chart-ranges").addEventListener("click", event => {
    const range = event.target.dataset.range;
    if (!range) return;
    setChartRange(range);
    renderHistory();
  });
  const chart = byId("history-chart");
  chart.addEventListener("pointerdown", startChartPointer);
  chart.addEventListener("pointermove", moveChartPointer);
  chart.addEventListener("pointerup", endChartPointer);
  chart.addEventListener("pointercancel", endChartPointer);
  chart.addEventListener("lostpointercapture", endChartPointer);
  chart.addEventListener("keydown", stepChart);
  new ResizeObserver(() => { if (currentPage === "history" && !byId("chart-area").hidden) renderHistory(); }).observe(byId("chart-area"));
  window.addEventListener("hashchange", showPage);
  document.addEventListener("visibilitychange", () => {
    if (!document.hidden) {
      loadStatus();
      if (currentPage === "history") loadHistory();
    }
  });
  renderStatus();
  loadStatus();
  showPage();
  setInterval(() => { if (!document.hidden) loadStatus(); }, 2500);
  setInterval(() => { if (!document.hidden) renderStatus(); }, 1000);
  setInterval(() => { if (currentPage === "history" && !document.hidden && status.connection === "online") loadHistory(); }, 60000);
}

setup();
