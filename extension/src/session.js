/**
 * Visible extension page that owns the Web Bluetooth GATT session.
 */
import {
    BATT_UNKNOWN,
    CAM_UNKNOWN,
    CMD_CAMERA_TAP,
    CMD_MUTE_TAP,
    CMD_UUID,
    CONFIG_UUID,
    DEVICE_NAME,
    INFO_UUID,
    STATUS_PAIRING,
    STATUS_UUID,
    STATUS_WAIT,
    SVC_UUID,
    isReactionCmd,
    packSleepConfig,
    reactionIndex,
    sleepConfigValid,
    sleepStageName,
    statusName,
    unpackInfo,
    unpackSleepConfig,
} from "./protocol.js";

const statusEl = document.getElementById("status");
const connectBtn = document.getElementById("connect");
const saveBtn = document.getElementById("save");
const sleepForm = document.getElementById("sleep-form");
const sleepEnabledEl = document.getElementById("sleep-enabled");
const dimEl = document.getElementById("dim-s");
const offEl = document.getElementById("off-s");
const deepEl = document.getElementById("deep-s");
const sleepErrorEl = document.getElementById("sleep-error");
const fwEl = document.getElementById("fw");
const batteryEl = document.getElementById("battery");
const powerEl = document.getElementById("power");
const stageEl = document.getElementById("stage");
const meetEl = document.getElementById("meet");
const cameraEl = document.getElementById("camera");
const updateEl = document.getElementById("update");
const updateDeviceEl = document.getElementById("update-device");
const updateLatestEl = document.getElementById("update-latest");
const updateLinkEl = document.getElementById("update-link");

let device = null;
let cmdChar = null;
let statusChar = null;
let infoChar = null;
let configChar = null;
let writing = false;
let pendingStatus = null;
let syncToken = 0;
let lastStatus = STATUS_WAIT;
let lastCamera = CAM_UNKNOWN;
let lastReportedFirmware = "";

function setStatus(text) {
  statusEl.textContent = text;
}

function setControlsEnabled(enabled) {
  sleepEnabledEl.disabled = !enabled;
  dimEl.disabled = !enabled;
  offEl.disabled = !enabled;
  deepEl.disabled = !enabled;
  saveBtn.disabled = !enabled;
}

function clearDevice() {
  fwEl.textContent = "—";
  batteryEl.textContent = "—";
  powerEl.textContent = "—";
  stageEl.textContent = "—";
  setControlsEnabled(false);
}

function renderUpdate(update) {
  const available = Boolean(update && update.available);
  updateEl.style.display = available ? "block" : "none";
  if (!available) return;
  updateDeviceEl.textContent = update.deviceFirmware || "—";
  updateLatestEl.textContent = update.latest || "—";
  if (update.url) updateLinkEl.href = update.url;
}

async function reportFirmware(version) {
  if (!version || version === lastReportedFirmware) return;
  lastReportedFirmware = version;
  try {
    renderUpdate(
      await chrome.runtime.sendMessage({ type: "device-firmware", version }),
    );
  } catch (_err) {
    lastReportedFirmware = "";
    /* Session can still run if the update check fails. */
  }
}

function renderInfo(info) {
  if (!info) return;
  fwEl.textContent = info.firmware;
  void reportFirmware(info.firmware);
  batteryEl.textContent =
    info.battery === BATT_UNKNOWN ? "unknown" : `${info.battery}%`;
  const power = [];
  if (info.usb) power.push("USB");
  if (info.charging) power.push("charging");
  powerEl.textContent = power.length ? power.join(" · ") : "battery";
  stageEl.textContent = sleepStageName(info.stage);
}

function renderMeet(state) {
  const status =
    state && typeof state.status === "number" ? state.status : STATUS_WAIT;
  meetEl.textContent = statusName(status);
  cameraEl.textContent =
    state && state.cameraOn === true
      ? "on"
      : state && state.cameraOn === false
        ? "off"
        : "unknown";
}

function fillConfig(cfg) {
  if (!cfg) return;
  sleepEnabledEl.checked = cfg.enabled;
  dimEl.value = String(cfg.dimS);
  offEl.value = String(cfg.offS);
  deepEl.value = String(cfg.deepS);
}

function readFormConfig() {
  return {
    enabled: sleepEnabledEl.checked,
    dimS: Number(dimEl.value),
    offS: Number(offEl.value),
    deepS: Number(deepEl.value),
  };
}

function bumpSync() {
  syncToken += 1;
  return syncToken;
}

async function writeStatus(status, camera) {
  const nextStatus = typeof status === "number" ? status : lastStatus;
  const nextCamera = typeof camera === "number" ? camera : lastCamera;
  if (typeof status !== "number" && typeof camera !== "number") return;
  lastStatus = nextStatus;
  lastCamera = nextCamera;
  pendingStatus = { status: nextStatus, camera: nextCamera };
  if (!statusChar || writing) return;
  writing = true;
  try {
    while (pendingStatus && statusChar) {
      const next = pendingStatus;
      pendingStatus = null;
      const payload = Uint8Array.of(next.status, next.camera);
      if (statusChar.properties.writeWithoutResponse) {
        await statusChar.writeValueWithoutResponse(payload);
      } else {
        await statusChar.writeValue(payload);
      }
    }
  } catch (err) {
    setStatus(`Status write failed: ${err.message}`);
  } finally {
    writing = false;
    if (pendingStatus && statusChar) {
      void writeStatus(pendingStatus.status, pendingStatus.camera);
    }
  }
}

async function syncFromMeet() {
  const token = bumpSync();
  const state = await chrome.runtime.sendMessage({ type: "helper-query" });
  if (token !== syncToken) return;
  const status =
    state && typeof state.status === "number" ? state.status : null;
  const camera =
    state && typeof state.camera === "number" ? state.camera : null;
  if (status == null && camera == null) return;
  await writeStatus(status, camera);
  if (token !== syncToken) return;
  renderMeet(state || { status: status ?? STATUS_WAIT });
  if (device && device.gatt && device.gatt.connected) {
    setStatus("Connected");
  }
}

async function runHelper(type, extra) {
  bumpSync();
  const result = await chrome.runtime.sendMessage({ type, ...extra });
  const token = bumpSync();
  if (
    result &&
    (typeof result.status === "number" || typeof result.camera === "number")
  ) {
    await writeStatus(result.status, result.camera);
    if (token === syncToken) renderMeet(result);
  }
}

async function onCmd(event) {
  const value = event.target.value;
  if (!value || value.byteLength < 1) return;
  const cmd = value.getUint8(0);
  if (cmd === CMD_MUTE_TAP) {
    await runHelper("fob-mute-tap");
    return;
  }
  if (cmd === CMD_CAMERA_TAP) {
    await runHelper("fob-camera-tap");
    return;
  }
  if (isReactionCmd(cmd)) {
    await runHelper("fob-react", { index: reactionIndex(cmd) });
  }
}

function onInfo(event) {
  renderInfo(unpackInfo(event.target.value));
}

async function refreshInfo() {
  if (!infoChar) return;
  try {
    renderInfo(unpackInfo(await infoChar.readValue()));
  } catch (_err) {
    /* Keep the last known snapshot if a poll fails. */
  }
}

async function connectGatt(selected) {
  device = selected;
  device.addEventListener("gattserverdisconnected", () => {
    cmdChar = null;
    statusChar = null;
    infoChar = null;
    configChar = null;
    clearDevice();
    setStatus(
      "Disconnected. Press the top PWR button if the fob slept, then Connect.",
    );
  });
  const server = await device.gatt.connect();
  const service = await server.getPrimaryService(SVC_UUID);
  cmdChar = await service.getCharacteristic(CMD_UUID);
  statusChar = await service.getCharacteristic(STATUS_UUID);
  infoChar = await service.getCharacteristic(INFO_UUID);
  configChar = await service.getCharacteristic(CONFIG_UUID);
  await cmdChar.startNotifications();
  cmdChar.addEventListener("characteristicvaluechanged", onCmd);
  if (infoChar.properties.notify) {
    await infoChar.startNotifications();
    infoChar.addEventListener("characteristicvaluechanged", onInfo);
  }
  fillConfig(unpackSleepConfig(await configChar.readValue()));
  renderInfo(unpackInfo(await infoChar.readValue()));
  setControlsEnabled(true);
  await writeStatus(STATUS_PAIRING, CAM_UNKNOWN);
  await syncFromMeet();
}

connectBtn.addEventListener("click", async () => {
  try {
    setStatus("Choose Meet Fob…");
    const selected = await navigator.bluetooth.requestDevice({
      filters: [{ name: DEVICE_NAME }, { services: [SVC_UUID] }],
      optionalServices: [SVC_UUID],
    });
    await connectGatt(selected);
  } catch (err) {
    setStatus(err.message || "Connect cancelled");
  }
});

sleepForm.addEventListener("submit", async (event) => {
  event.preventDefault();
  sleepErrorEl.textContent = "";
  const cfg = readFormConfig();
  if (!sleepConfigValid(cfg)) {
    sleepErrorEl.textContent =
      "Use 5–3600 seconds, with dim < screen off < deep sleep.";
    return;
  }
  if (!configChar) {
    sleepErrorEl.textContent = "Connect the fob before saving.";
    return;
  }
  try {
    await configChar.writeValue(packSleepConfig(cfg));
    fillConfig(unpackSleepConfig(await configChar.readValue()));
    await refreshInfo();
    sleepErrorEl.textContent = "Saved on the fob.";
  } catch (err) {
    sleepErrorEl.textContent = err.message || "Save failed";
  }
});

chrome.runtime.onMessage.addListener((msg) => {
  if (msg && msg.type === "meet-state") {
    void syncFromMeet();
  }
});

setInterval(() => {
  if (statusChar) void syncFromMeet();
  if (infoChar) void refreshInfo();
}, 300);

clearDevice();
void chrome.runtime.sendMessage({ type: "update-query" }).then(renderUpdate);
