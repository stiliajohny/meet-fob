/**
 * Routes Meet state and fob commands. GATT lives in session.html, not here.
 */
import {
  MODE_FACE,
  MODE_MEET,
  MODE_PROMPT,
  STATUS_LIVE,
  STATUS_MUTED,
  STATUS_WAIT,
  cameraByte,
} from "./protocol.js";
import { fetchLatestFirmware, isNewerVersion } from "./updates.js";

const SESSION_PATH = "session.html";
const UPDATE_ALARM = "firmware-update-check";
const STORE_DEVICE_FW = "deviceFirmware";
const STORE_UPDATE = "firmwareUpdate";
const ICON_DEFAULT = {
  16: "icons/icon16.png",
  48: "icons/icon48.png",
  128: "icons/icon128.png",
};
const ICON_UPDATE = {
  16: "icons/icon16-update.png",
  48: "icons/icon48-update.png",
  128: "icons/icon128-update.png",
};

let lastReleaseCheckMs = 0;
let lastRelease = null;
let meetCallActive = false;
let meetDecision = null;

async function meetTabs() {
  return chrome.tabs.query({ url: "https://meet.google.com/*" });
}

async function sendMeet(type, extra) {
  const tabs = await meetTabs();
  for (const tab of tabs) {
    if (tab.id == null) continue;
    try {
      const result = await chrome.tabs.sendMessage(tab.id, { type, ...extra });
      if (result && (result.inCall || result.ok)) return result;
    } catch (_err) {
      /* Tab has no content script yet. */
    }
  }
  return { ok: false, inCall: false, muted: false, cameraOn: null };
}

async function queryMeet() {
  return sendMeet("meet-query");
}

function statusFromMeet(state) {
  if (!state || !state.inCall) return STATUS_WAIT;
  if (state.muted === true) return STATUS_MUTED;
  if (state.muted === false) return STATUS_LIVE;
  return null;
}

function payloadFromMeet(state) {
  const cameraKnown =
    state && (state.cameraOn === true || state.cameraOn === false);
  return {
    ...state,
    status: statusFromMeet(state),
    camera: cameraKnown ? cameraByte(state.cameraOn) : null,
    inCall: Boolean(state && state.inCall),
    mode: currentMode(),
    prompt: meetCallActive && meetDecision == null,
    decision: meetDecision,
  };
}

/** Face until a call is confirmed, Prompt while asking, Meet after Yes. */
function currentMode() {
  if (!meetCallActive) return MODE_FACE;
  if (meetDecision === "yes") return MODE_MEET;
  if (meetDecision === "no") return MODE_FACE;
  return MODE_PROMPT;
}

async function setMeetPrompt(show) {
  const tabs = await meetTabs();
  for (const tab of tabs) {
    if (tab.id == null) continue;
    try {
      await chrome.tabs.sendMessage(tab.id, {
        type: show ? "meet-prompt-show" : "meet-prompt-hide",
      });
    } catch (_err) {
      /* Tab has no content script yet. */
    }
  }
}

/** Track call start/end and keep the Meet-tab prompt in sync. */
async function noteMeetCall(state) {
  const inCall = Boolean(state && state.inCall);
  if (inCall && !meetCallActive) {
    meetDecision = null;
  }
  if (!inCall) {
    meetDecision = null;
  }
  meetCallActive = inCall;
  await setMeetPrompt(meetCallActive && meetDecision == null);
}

async function answerMeetPrompt(yes) {
  if (!meetCallActive) {
    meetDecision = null;
    await setMeetPrompt(false);
    return payloadFromMeet(await queryMeet());
  }
  meetDecision = yes ? "yes" : "no";
  await setMeetPrompt(false);
  return payloadFromMeet(await queryMeet());
}

async function setBadge(status) {
  const map = {
    [STATUS_LIVE]: { text: "ON", color: "#0F9D58" },
    [STATUS_MUTED]: { text: "OFF", color: "#D7263D" },
    [STATUS_WAIT]: { text: "", color: "#5F6368" },
  };
  const badge = map[status] || map[STATUS_WAIT];
  await chrome.action.setBadgeText({ text: badge.text });
  await chrome.action.setBadgeBackgroundColor({ color: badge.color });
}

/** Swap the toolbar icon when a newer device firmware is published. */
async function applyUpdateIcon(updateAvailable) {
  await chrome.action.setIcon({
    path: updateAvailable ? ICON_UPDATE : ICON_DEFAULT,
  });
  await chrome.action.setTitle({
    title: updateAvailable ? "Meet Fob — firmware update available" : "Meet Fob",
  });
}

async function readUpdateState() {
  const stored = await chrome.storage.local.get([STORE_DEVICE_FW, STORE_UPDATE]);
  return {
    deviceFirmware: stored[STORE_DEVICE_FW] || "",
    update: stored[STORE_UPDATE] || {
      available: false,
      latest: "",
      url: "",
    },
  };
}

/** Fetch the latest release, with a short cache so BLE polls stay cheap. */
async function latestRelease() {
  const now = Date.now();
  if (lastRelease && now - lastReleaseCheckMs < 5 * 60 * 1000) {
    return lastRelease;
  }
  try {
    lastRelease = await fetchLatestFirmware();
  } catch (_err) {
    lastRelease = null;
  }
  lastReleaseCheckMs = now;
  return lastRelease;
}

/** Compare the last known fob version with the latest GitHub release. */
async function refreshFirmwareUpdate() {
  const { deviceFirmware } = await readUpdateState();
  const latest = await latestRelease();
  const available = Boolean(
    latest && deviceFirmware && isNewerVersion(latest.version, deviceFirmware),
  );
  const update = {
    available,
    latest: latest ? latest.version : "",
    url: latest ? latest.url : "",
    deviceFirmware,
  };
  await chrome.storage.local.set({ [STORE_UPDATE]: update });
  await applyUpdateIcon(available);
  return update;
}

async function rememberDeviceFirmware(version) {
  if (!version) return refreshFirmwareUpdate();
  await chrome.storage.local.set({ [STORE_DEVICE_FW]: version });
  return refreshFirmwareUpdate();
}

chrome.runtime.onInstalled.addListener(() => {
  chrome.alarms.create(UPDATE_ALARM, { periodInMinutes: 360 });
  void refreshFirmwareUpdate();
});

chrome.runtime.onStartup.addListener(() => {
  void refreshFirmwareUpdate();
});

chrome.alarms.onAlarm.addListener((alarm) => {
  if (alarm && alarm.name === UPDATE_ALARM) {
    lastReleaseCheckMs = 0;
    void refreshFirmwareUpdate();
  }
});

chrome.action.onClicked.addListener(async () => {
  const url = chrome.runtime.getURL(SESSION_PATH);
  const existing = await chrome.tabs.query({ url });
  if (existing[0] && existing[0].id != null) {
    await chrome.tabs.update(existing[0].id, { active: true });
    return;
  }
  await chrome.tabs.create({ url });
});

chrome.runtime.onMessage.addListener((msg, sender, sendResponse) => {
  (async () => {
    if (!msg || !msg.type) return;
    if (msg.type === "meet-state") {
      await noteMeetCall(msg);
      const payload = payloadFromMeet(msg);
      if (typeof payload.status === "number") {
        await setBadge(payload.status);
      }
      sendResponse(payload);
      return;
    }
    if (msg.type === "meet-prompt-yes" || msg.type === "fob-meet-yes") {
      sendResponse(await answerMeetPrompt(true));
      return;
    }
    if (msg.type === "meet-prompt-no" || msg.type === "fob-meet-no") {
      sendResponse(await answerMeetPrompt(false));
      return;
    }
    if (msg.type === "meet-prompt-reopen") {
      if (meetCallActive) {
        meetDecision = null;
        await setMeetPrompt(true);
      }
      sendResponse(payloadFromMeet(await queryMeet()));
      return;
    }
    if (msg.type === "fob-mute-tap") {
      const result = await sendMeet("meet-toggle");
      const payload = payloadFromMeet(result.ok ? result : await queryMeet());
      if (typeof payload.status === "number") {
        await setBadge(payload.status);
      }
      sendResponse(payload);
      return;
    }
    if (msg.type === "fob-camera-tap") {
      const result = await sendMeet("meet-camera");
      const payload = payloadFromMeet(result.ok ? result : await queryMeet());
      if (typeof payload.status === "number") {
        await setBadge(payload.status);
      }
      sendResponse(payload);
      return;
    }
    if (msg.type === "fob-react") {
      const result = await sendMeet("meet-react", { index: msg.index });
      sendResponse(payloadFromMeet(result));
      return;
    }
    if (msg.type === "helper-query") {
      const meet = await queryMeet();
      await noteMeetCall(meet);
      const payload = payloadFromMeet(meet);
      if (typeof payload.status === "number") {
        await setBadge(payload.status);
      }
      sendResponse(payload);
      return;
    }
    if (msg.type === "device-firmware") {
      sendResponse(await rememberDeviceFirmware(msg.version));
      return;
    }
    if (msg.type === "update-query") {
      sendResponse(await refreshFirmwareUpdate());
    }
  })();
  return true;
});
