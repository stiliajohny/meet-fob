/**
 * Meet tab helper: mute, camera, and standard reactions.
 * Meet has no public control API; selectors can break if the DOM changes.
 */
(() => {
  const POLL_MS = 150;
  const REACTIONS = ["💖", "👍", "🎉", "👏", "😂", "😮", "😢", "🤔", "👎"];
  const REACTION_NAMES = [
    "heart",
    "thumbs up",
    "party",
    "clap",
    "laugh",
    "surprise",
    "sad",
    "thinking",
    "thumbs down",
  ];

  function visible(el) {
    if (!el) return false;
    const style = window.getComputedStyle(el);
    return style.display !== "none" && style.visibility !== "hidden";
  }

  function labelOf(el) {
    return (
      el.getAttribute("aria-label") ||
      el.getAttribute("data-tooltip") ||
      el.getAttribute("title") ||
      ""
    ).toLowerCase();
  }

  function findButton(match) {
    const nodes = document.querySelectorAll(
      'button, div[role="button"], [data-is-muted]',
    );
    for (const el of nodes) {
      if (!visible(el)) continue;
      if (match(el, labelOf(el))) {
        return el.closest("button, div[role='button']") || el;
      }
    }
    return null;
  }

  function findMuteButton() {
    return findButton((el, label) => {
      const isCamera =
        label.includes("camera") ||
        label.includes("video") ||
        label.includes("webcam");
      const isMic =
        label.includes("microphone") ||
        label.includes("mic ") ||
        label.endsWith(" mic") ||
        (el.hasAttribute("data-is-muted") && !isCamera);
      return !isCamera && isMic;
    });
  }

  function findCameraButton() {
    return findButton((_el, label) => {
      const cameraWord =
        label.includes("camera") ||
        label.includes("webcam") ||
        (label.includes("video") && !label.includes("layout"));
      return (
        cameraWord &&
        !label.includes("microphone") &&
        (label.includes("turn on") ||
          label.includes("turn off") ||
          label.includes("camera is") ||
          label.includes("video is"))
      );
    });
  }

  function findReactionsToggle() {
    return findButton((_el, label) => {
      return (
        label.includes("send a reaction") ||
        label.includes("send reaction") ||
        label === "reactions" ||
        label.includes("emoji")
      );
    });
  }

  function readMuted(btn) {
    if (!btn) return null;
    const host = btn.hasAttribute("data-is-muted")
      ? btn
      : btn.querySelector("[data-is-muted]") || btn;
    if (host.hasAttribute("data-is-muted")) {
      return host.getAttribute("data-is-muted") === "true";
    }
    const label = labelOf(btn);
    if (
      label.includes("turn on microphone") ||
      label.includes("unmute") ||
      label.includes("microphone is off")
    ) {
      return true;
    }
    if (
      label.includes("turn off microphone") ||
      label.includes("microphone is on")
    ) {
      return false;
    }
    return null;
  }

  function readCameraOn(btn) {
    if (!btn) return null;
    const label = labelOf(btn);
    if (
      label.includes("turn on camera") ||
      label.includes("turn on video") ||
      label.includes("camera is off") ||
      label.includes("video is off")
    ) {
      return false;
    }
    if (
      label.includes("turn off camera") ||
      label.includes("turn off video") ||
      label.includes("camera is on") ||
      label.includes("video is on")
    ) {
      return true;
    }
    return null;
  }

  function snapshot() {
    const muteBtn = findMuteButton();
    const camBtn = findCameraButton();
    const muted = readMuted(muteBtn);
    const cameraOn = readCameraOn(camBtn);
    const inCall =
      (Boolean(muteBtn) && muted !== null) ||
      (Boolean(camBtn) && cameraOn !== null);
    return {
      inCall,
      muted,
      cameraOn,
    };
  }

  function toggleMute() {
    const btn = findMuteButton();
    if (!btn) return false;
    btn.click();
    return true;
  }

  function toggleCamera() {
    const btn = findCameraButton();
    if (!btn) return false;
    btn.click();
    return true;
  }

  function emojiOf(el) {
    const bits = [
      el.getAttribute("data-emoji"),
      el.getAttribute("aria-label"),
      el.getAttribute("alt"),
      el.querySelector("img") && el.querySelector("img").alt,
      el.textContent,
    ]
      .filter(Boolean)
      .join(" ");
    return bits;
  }

  function reactionButtons() {
    return [...document.querySelectorAll('button, [role="button"]')].filter(
      (btn) => {
        if (!visible(btn)) return false;
        const text = emojiOf(btn);
        return REACTIONS.some((emoji) => text.includes(emoji));
      },
    );
  }

  function findReactionButton(index) {
    const emoji = REACTIONS[index];
    const name = REACTION_NAMES[index];
    const buttons = reactionButtons();
    return (
      buttons.find((btn) => emojiOf(btn).includes(emoji)) ||
      buttons.find((btn) => labelOf(btn).includes(name)) ||
      null
    );
  }

  function wait(ms) {
    return new Promise((resolve) => setTimeout(resolve, ms));
  }

  async function sendReaction(index) {
    if (index < 0 || index >= REACTIONS.length) return false;
    let btn = findReactionButton(index);
    const toggle = findReactionsToggle();
    if (!btn && toggle) {
      toggle.click();
      for (let i = 0; i < 8 && !btn; i++) {
        await wait(80);
        btn = findReactionButton(index);
      }
    }
    if (!btn) return false;
    btn.click();
    return true;
  }

  let last = "";
  function publish() {
    const state = snapshot();
    const key = `${state.inCall}:${state.muted}:${state.cameraOn}`;
    if (key === last) return;
    last = key;
    chrome.runtime
      .sendMessage({ type: "meet-state", ...state })
      .catch(() => {});
  }

  async function snapshotAfterChange(before) {
    for (let i = 0; i < 8; i++) {
      await wait(40);
      const next = snapshot();
      if (next.muted !== before.muted || next.cameraOn !== before.cameraOn) {
        return next;
      }
    }
    return snapshot();
  }

  chrome.runtime.onMessage.addListener((msg, _sender, sendResponse) => {
    if (!msg || !msg.type) return false;
    if (msg.type === "meet-toggle") {
      const before = snapshot();
      const ok = toggleMute();
      void snapshotAfterChange(before).then((state) => {
        sendResponse({ ok, ...state });
      });
      return true;
    }
    if (msg.type === "meet-camera") {
      const before = snapshot();
      const ok = toggleCamera();
      void snapshotAfterChange(before).then((state) => {
        sendResponse({ ok, ...state });
      });
      return true;
    }
    if (msg.type === "meet-react") {
      void sendReaction(Number(msg.index)).then((ok) => {
        sendResponse({ ok, ...snapshot() });
      });
      return true;
    }
    if (msg.type === "meet-query") {
      sendResponse(snapshot());
      return true;
    }
    return false;
  });

  publish();
  setInterval(publish, POLL_MS);
})();
