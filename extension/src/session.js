/**
 * Visible extension page that owns the Web Bluetooth GATT session.
 */
import { flashBoot, requestBootPort } from "./flash-boot.js";
import { flashBle, flashCdc, requestAppPort } from "./flash-ota.js";
import {
    BATT_UNKNOWN,
    CAM_UNKNOWN,
    CHARACTERS,
    CHAR_LUMA,
    CMD_CAMERA_TAP,
    CMD_MEET_NO,
    CMD_MEET_YES,
    CMD_MUTE_TAP,
    CMD_UUID,
    CONFIG_UUID,
    DEVICE_NAME,
    INFO_UUID,
    MODE_FACE,
    MODE_MEET,
    MODE_PROMPT,
    OTA_CTRL_UUID,
    STATUS_LIVE,
    STATUS_MUTED,
    STATUS_UUID,
    STATUS_WAIT,
    SVC_UUID,
    characterId,
    characterName,
    isReactionCmd,
    packSleepConfig,
    packStatus,
    reactionIndex,
    sleepConfigValid,
    sleepStageName,
    statusName,
    unpackInfo,
    unpackSleepConfig,
} from "./protocol.js";
import {
    digestMatches,
    downloadAsset,
    fetchFirmwareReleases,
    sha256Bytes,
    supportsOta,
} from "./updates.js";

const statusEl = document.getElementById("status");
const statusDetailEl = document.getElementById("status-detail");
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
const releaseEl = document.getElementById("release");
const flashBleBtn = document.getElementById("flash-ble");
const flashUsbBtn = document.getElementById("flash-usb");
const flashBootBtn = document.getElementById("flash-boot");
const flashProgressEl = document.getElementById("flash-progress");
const flashStatusEl = document.getElementById("flash-status");
const characterListEl = document.getElementById("character-list");
const characterNowEl = document.getElementById("character-now");
const promptEl = document.getElementById("meet-prompt");
const promptYesBtn = document.getElementById("meet-yes");
const promptNoBtn = document.getElementById("meet-no");
const modeEl = document.getElementById("fob-mode");
const tabListEl = document.querySelector(".tabs");
const openFirmwareBtn = document.getElementById("open-firmware");
const TABS = ["overview", "character", "device", "firmware"];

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
let lastMode = MODE_FACE;
let lastCharacter = CHAR_LUMA;
let lastReportedFirmware = "";
let gattService = null;
let deviceOta = false;
let releases = [];
let flashing = false;
let inCall = false;
const STORE_CHARACTER = "character";

function setStatus(text) {
  const message = String(text || "");
  const lower = message.toLowerCase();
  let state = "idle";
  let label = message;
  if (lower.startsWith("connected")) {
    state = "connected";
    label = "Connected";
  } else if (lower.includes("choose") || lower.includes("connecting")) {
    state = "busy";
    label = "Connecting";
  } else if (lower.includes("disconnect")) {
    state = "error";
    label = "Disconnected";
  } else if (lower.includes("status write failed")) {
    state = "error";
    label = "Write failed";
  } else if (
    lower.includes("fail") ||
    lower.includes("cancel") ||
    lower.includes("error") ||
    lower.includes("gesture")
  ) {
    state = "error";
    label = lower.includes("cancel") ? "Connect cancelled" : "Connect failed";
  }
  statusEl.textContent = label;
  statusEl.title = message;
  statusEl.dataset.state = state;
  if (statusDetailEl) {
    const showDetail = message && message !== label && label !== "Connected";
    statusDetailEl.hidden = !showDetail;
    statusDetailEl.textContent = showDetail ? message : "";
    statusDetailEl.dataset.kind = state === "error" ? "error" : "";
  }
}

/**
 * Show one helper section and hide the rest.
 * @param {string} name Tab id suffix.
 * @param {boolean} [focusTab] Move keyboard focus to the tab.
 */
function showTab(name, focusTab) {
  const next = TABS.includes(name) ? name : "overview";
  for (const tab of TABS) {
    const selected = tab === next;
    const tabBtn = document.getElementById(`tab-${tab}`);
    const panel = document.getElementById(`panel-${tab}`);
    if (tabBtn) {
      tabBtn.setAttribute("aria-selected", selected ? "true" : "false");
      tabBtn.tabIndex = selected ? 0 : -1;
      if (selected && focusTab) tabBtn.focus();
    }
    if (panel) {
      panel.hidden = !selected;
      panel.dataset.active = selected ? "true" : "false";
    }
  }
}

/** Highlight the idle character cards to match the saved choice. */
function renderCharacterChoice() {
  if (characterNowEl) characterNowEl.textContent = characterName(lastCharacter);
  if (!characterListEl) return;
  for (const input of characterListEl.querySelectorAll("input")) {
    input.checked = Number(input.value) === lastCharacter;
  }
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

function selectedRelease() {
  return releases.find((item) => item.version === releaseEl.value) || null;
}

function setFlashStatus(text) {
  flashStatusEl.textContent = text || "";
  const lower = String(text || "").toLowerCase();
  flashStatusEl.dataset.kind = !text
    ? ""
    : lower.includes("fail") ||
        lower.includes("blocked") ||
        lower.includes("need") ||
        lower.includes("hash") ||
        lower.includes("choose a")
      ? "error"
      : lower.includes("complete")
        ? "ok"
        : "";
}

function setFlashProgress(percent) {
  if (percent == null) {
    flashProgressEl.hidden = true;
    flashProgressEl.value = 0;
    return;
  }
  flashProgressEl.hidden = false;
  flashProgressEl.value = Math.max(0, Math.min(100, percent));
}

function refreshFlashButtons() {
  const release = selectedRelease();
  const blocked = flashing || inCall || !release;
  flashBleBtn.disabled =
    blocked || !device || !gattService || !deviceOta || !release.ota;
  flashUsbBtn.disabled = blocked || !release.ota;
  flashBootBtn.disabled = blocked || !release.full;
}

function renderUpdate(update) {
  const available = Boolean(update && update.available);
  updateEl.dataset.show = available ? "true" : "false";
  if (!available) return;
  updateDeviceEl.textContent = update.deviceFirmware || "—";
  updateLatestEl.textContent = update.latest || "—";
}

async function loadReleases() {
  try {
    releases = await fetchFirmwareReleases();
  } catch (_err) {
    releases = [];
  }
  releaseEl.replaceChildren();
  if (!releases.length) {
    const option = document.createElement("option");
    option.value = "";
    option.textContent = "No GitHub releases found";
    releaseEl.append(option);
    refreshFlashButtons();
    return;
  }
  for (const release of releases) {
    const option = document.createElement("option");
    option.value = release.version;
    option.textContent = release.ota
      ? `${release.version}`
      : `${release.version} (BOOT flash only)`;
    releaseEl.append(option);
  }
  refreshFlashButtons();
}

async function prepareImage(kind) {
  const release = selectedRelease();
  if (!release) throw new Error("Choose a GitHub release first");
  if (inCall) throw new Error("End the Meet call before flashing");
  const asset = kind === "full" ? release.full : release.app;
  if (!asset) {
    throw new Error(
      kind === "full"
        ? "That release has no meet-fob-full.bin"
        : "That release has no app image",
    );
  }
  setFlashStatus(`Downloading ${release.version}…`);
  const image = await downloadAsset(asset);
  const sha = await sha256Bytes(image);
  if (!digestMatches(sha, asset.digest)) {
    throw new Error("Downloaded firmware hash does not match GitHub");
  }
  return { release, image, sha };
}

async function runFlash(kind) {
  if (flashing) return;
  flashing = true;
  refreshFlashButtons();
  setFlashProgress(0);
  try {
    if (kind === "ble") {
      if (!gattService || !deviceOta) {
        throw new Error("Connect a 1.2.0 or newer fob over BLE first");
      }
      const { image, sha } = await prepareImage("app");
      setFlashStatus("Installing over BLE…");
      await flashBle(gattService, image, sha, (status) => {
        setFlashProgress(status.percent);
        setFlashStatus(`BLE install ${status.percent}%`);
      });
      setFlashStatus("BLE install complete. Reconnect after the fob reboots.");
    } else if (kind === "usb") {
      const release = selectedRelease();
      if (!release || !release.ota) {
        throw new Error("Running USB install needs firmware 1.2.0 or newer");
      }
      const { image, sha } = await prepareImage("app");
      setFlashStatus("Choose the running Meet Fob USB port…");
      const port = await requestAppPort();
      await flashCdc(port, image, sha, (status) => {
        setFlashProgress(status.percent);
        setFlashStatus(`USB install ${status.percent}%`);
      });
      setFlashStatus("USB install complete. The fob is rebooting.");
    } else {
      const { image } = await prepareImage("full");
      setFlashStatus(
        "Power off, hold BOOT, power on, then choose the download port…",
      );
      const port = await requestBootPort();
      const info = port.getInfo ? port.getInfo() : {};
      if (info.usbProductId === 0x80f0) {
        throw new Error(
          "That port is the running fob. Use BOOT mode for a full flash.",
        );
      }
      await flashBoot(port, image, (written, total) => {
        const percent = total ? Math.floor((written * 100) / total) : 0;
        setFlashProgress(percent);
        setFlashStatus(`BOOT flash ${percent}%`);
      });
      setFlashStatus("BOOT flash complete. The fob is rebooting.");
    }
    setFlashProgress(100);
  } catch (err) {
    setFlashStatus(err.message || "Flash failed");
    setFlashProgress(null);
  } finally {
    flashing = false;
    refreshFlashButtons();
  }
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
  deviceOta = Boolean(info.ota) || supportsOta(info.firmware);
  refreshFlashButtons();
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
  inCall =
    Boolean(state && state.inCall) ||
    status === STATUS_LIVE ||
    status === STATUS_MUTED;
  refreshFlashButtons();
  cameraEl.textContent =
    state && state.cameraOn === true
      ? "on"
      : state && state.cameraOn === false
        ? "off"
        : "unknown";
  const mode = state && typeof state.mode === "number" ? state.mode : MODE_FACE;
  if (modeEl) {
    modeEl.textContent =
      mode === MODE_MEET
        ? "Meet controls"
        : mode === MODE_PROMPT
          ? "asking"
          : "faces";
  }
  if (promptEl) {
    const show = Boolean(state && state.prompt);
    promptEl.hidden = !show;
    promptEl.dataset.show = show ? "true" : "false";
  }
  renderCharacterChoice();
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

async function writeStatus(status, camera, mode, character) {
  const nextStatus = typeof status === "number" ? status : lastStatus;
  const nextCamera = typeof camera === "number" ? camera : lastCamera;
  const nextMode = typeof mode === "number" ? mode : lastMode;
  const nextCharacter =
    typeof character === "number" ? character : lastCharacter;
  if (
    typeof status !== "number" &&
    typeof camera !== "number" &&
    typeof mode !== "number" &&
    typeof character !== "number"
  ) {
    return;
  }
  lastStatus = nextStatus;
  lastCamera = nextCamera;
  lastMode = nextMode;
  lastCharacter = nextCharacter;
  pendingStatus = {
    status: nextStatus,
    camera: nextCamera,
    mode: nextMode,
    character: nextCharacter,
  };
  if (!statusChar || writing) return;
  writing = true;
  try {
    while (pendingStatus && statusChar) {
      const next = pendingStatus;
      pendingStatus = null;
      const payload = packStatus(
        next.status,
        next.camera,
        next.mode,
        next.character,
      );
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
      void writeStatus(
        pendingStatus.status,
        pendingStatus.camera,
        pendingStatus.mode,
        pendingStatus.character,
      );
    }
  }
}

async function syncFromMeet() {
  if (flashing) return;
  const token = bumpSync();
  const state = await chrome.runtime.sendMessage({ type: "helper-query" });
  if (token !== syncToken) return;
  const status =
    state && typeof state.status === "number" ? state.status : null;
  const camera =
    state && typeof state.camera === "number" ? state.camera : null;
  const mode = state && typeof state.mode === "number" ? state.mode : MODE_FACE;
  if (status == null && camera == null) return;
  await writeStatus(status, camera, mode, lastCharacter);
  if (token !== syncToken) return;
  renderMeet(state || { status: status ?? STATUS_WAIT, mode });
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
    await writeStatus(result.status, result.camera, result.mode, lastCharacter);
    if (token === syncToken) renderMeet(result);
  }
}

async function onCmd(event) {
  const value = event.target.value;
  if (!value || value.byteLength < 1) return;
  const cmd = value.getUint8(0);
  if (cmd === CMD_MEET_YES) {
    await runHelper("fob-meet-yes");
    return;
  }
  if (cmd === CMD_MEET_NO) {
    await runHelper("fob-meet-no");
    return;
  }
  if (cmd === CMD_MUTE_TAP) {
    if (lastMode !== MODE_MEET) return;
    await runHelper("fob-mute-tap");
    return;
  }
  if (cmd === CMD_CAMERA_TAP) {
    if (lastMode !== MODE_MEET) return;
    await runHelper("fob-camera-tap");
    return;
  }
  if (isReactionCmd(cmd)) {
    if (lastMode !== MODE_MEET) return;
    await runHelper("fob-react", { index: reactionIndex(cmd) });
  }
}

function onInfo(event) {
  renderInfo(unpackInfo(event.target.value));
}

async function refreshInfo() {
  if (flashing || !infoChar) return;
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
    gattService = null;
    deviceOta = false;
    refreshFlashButtons();
    clearDevice();
    setStatus(
      "Disconnected. Press the top PWR button if the fob slept, then Connect.",
    );
  });
  const server = await device.gatt.connect();
  const service = await server.getPrimaryService(SVC_UUID);
  gattService = service;
  cmdChar = await service.getCharacteristic(CMD_UUID);
  statusChar = await service.getCharacteristic(STATUS_UUID);
  infoChar = await service.getCharacteristic(INFO_UUID);
  configChar = await service.getCharacteristic(CONFIG_UUID);
  try {
    await service.getCharacteristic(OTA_CTRL_UUID);
    deviceOta = true;
  } catch (_err) {
    deviceOta = false;
  }
  await cmdChar.startNotifications();
  cmdChar.addEventListener("characteristicvaluechanged", onCmd);
  if (infoChar.properties.notify) {
    await infoChar.startNotifications();
    infoChar.addEventListener("characteristicvaluechanged", onInfo);
  }
  fillConfig(unpackSleepConfig(await configChar.readValue()));
  renderInfo(unpackInfo(await infoChar.readValue()));
  setControlsEnabled(true);
  await writeStatus(STATUS_WAIT, CAM_UNKNOWN, MODE_FACE, lastCharacter);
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

if (globalThis.chrome && chrome.runtime && chrome.runtime.onMessage) {
  chrome.runtime.onMessage.addListener((msg) => {
    if (msg && msg.type === "meet-state" && !flashing) {
      void syncFromMeet();
    }
  });
}

setInterval(() => {
  if (flashing) return;
  if (statusChar) void syncFromMeet();
  if (infoChar) void refreshInfo();
}, 300);

releaseEl.addEventListener("change", refreshFlashButtons);
flashBleBtn.addEventListener("click", () => {
  void runFlash("ble");
});
flashUsbBtn.addEventListener("click", () => {
  void runFlash("usb");
});
flashBootBtn.addEventListener("click", () => {
  void runFlash("boot");
});

async function loadCharacter() {
  if (!globalThis.chrome || !chrome.storage || !chrome.storage.local) {
    lastCharacter = CHAR_LUMA;
    renderCharacterChoice();
    return;
  }
  const stored = await chrome.storage.local.get([STORE_CHARACTER]);
  lastCharacter = characterId(stored[STORE_CHARACTER]);
  renderCharacterChoice();
}

/**
 * Persist the idle character and send it to a connected fob.
 * @param {number} next Character id.
 */
async function selectCharacter(next) {
  lastCharacter = characterId(next);
  renderCharacterChoice();
  if (globalThis.chrome && chrome.storage && chrome.storage.local) {
    await chrome.storage.local.set({ [STORE_CHARACTER]: lastCharacter });
  }
  if (statusChar) {
    await writeStatus(lastStatus, lastCamera, lastMode, lastCharacter);
  }
  if (device && device.gatt && device.gatt.connected) {
    setStatus("Connected");
  }
}

if (characterListEl) {
  for (const item of CHARACTERS) {
    const label = document.createElement("label");
    label.className = "choice";
    const input = document.createElement("input");
    input.type = "radio";
    input.name = "character";
    input.value = String(item.id);
    input.checked = item.id === lastCharacter;
    input.setAttribute("aria-label", item.name);
    const preview = document.createElement("div");
    preview.className = `preview ${item.key}`;
    preview.setAttribute("aria-hidden", "true");
    preview.innerHTML = [
      '<span class="sprite">',
      '<span class="body"></span>',
      '<span class="plate"></span>',
      '<span class="accent"></span>',
      '<span class="led"></span>',
      '<span class="cheek left"></span>',
      '<span class="cheek right"></span>',
      '<span class="eye left"><span class="pupil"></span><span class="shine"></span></span>',
      '<span class="eye right"><span class="pupil"></span><span class="shine"></span></span>',
      '<span class="mouth"></span>',
      "</span>",
    ].join("");
    const name = document.createElement("strong");
    name.textContent = item.name;
    label.append(input, preview, name);
    characterListEl.append(label);
  }
  characterListEl.addEventListener("change", (event) => {
    const input = event.target;
    if (!(input instanceof HTMLInputElement) || input.name !== "character") {
      return;
    }
    void selectCharacter(Number(input.value));
  });
}

if (tabListEl) {
  tabListEl.addEventListener("click", (event) => {
    const tab = event.target.closest("[role='tab']");
    if (!tab) return;
    showTab(tab.id.replace("tab-", ""), false);
  });
  tabListEl.addEventListener("keydown", (event) => {
    const index = TABS.findIndex(
      (name) =>
        document.getElementById(`tab-${name}`) === document.activeElement,
    );
    if (index < 0) return;
    let next = index;
    if (event.key === "ArrowRight" || event.key === "ArrowDown") {
      next = (index + 1) % TABS.length;
    } else if (event.key === "ArrowLeft" || event.key === "ArrowUp") {
      next = (index - 1 + TABS.length) % TABS.length;
    } else if (event.key === "Home") {
      next = 0;
    } else if (event.key === "End") {
      next = TABS.length - 1;
    } else {
      return;
    }
    event.preventDefault();
    showTab(TABS[next], true);
  });
}

if (openFirmwareBtn) {
  openFirmwareBtn.addEventListener("click", () => {
    showTab("firmware", true);
  });
}

if (promptYesBtn) {
  promptYesBtn.addEventListener("click", () => {
    void runHelper("meet-prompt-yes");
  });
}
if (promptNoBtn) {
  promptNoBtn.addEventListener("click", () => {
    void runHelper("meet-prompt-no");
  });
}

showTab("overview");
clearDevice();
refreshFlashButtons();
renderCharacterChoice();
void loadReleases();
void loadCharacter();
if (globalThis.chrome && chrome.runtime && chrome.runtime.sendMessage) {
  void chrome.runtime.sendMessage({ type: "update-query" }).then(renderUpdate);
}
