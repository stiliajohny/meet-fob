/** GitHub release checks and firmware asset downloads for Meet Fob. */

export const RELEASES_API_URL =
  "https://api.github.com/repos/stiliajohny/meet-fob/releases";
export const RELEASES_LATEST_URL =
  "https://github.com/stiliajohny/meet-fob/releases/latest";
export const APP_BIN_NAME = "esp32s3_meet_fob.bin";
export const FULL_BIN_NAME = "meet-fob-full.bin";

/**
 * Parse a dotted firmware version, with or without a leading v.
 * @param {string} value
 * @returns {[number, number, number] | null}
 */
export function parseVersion(value) {
  const match = String(value || "")
    .trim()
    .replace(/^v/i, "")
    .match(/^(\d+)\.(\d+)\.(\d+)/);
  if (!match) return null;
  return [Number(match[1]), Number(match[2]), Number(match[3])];
}

/**
 * True when latest is a strictly newer major.minor.patch than current.
 * @param {string} latest
 * @param {string} current
 * @returns {boolean}
 */
export function isNewerVersion(latest, current) {
  const a = parseVersion(latest);
  const b = parseVersion(current);
  if (!a || !b) return false;
  for (let i = 0; i < 3; i += 1) {
    if (a[i] > b[i]) return true;
    if (a[i] < b[i]) return false;
  }
  return false;
}

/**
 * True when this firmware can take BLE or running-app USB OTA.
 * v1.1.0 and older only support BOOT USB flash.
 * @param {string} version
 * @returns {boolean}
 */
export function supportsOta(version) {
  const parsed = parseVersion(version);
  if (!parsed) return false;
  if (parsed[0] > 1) return true;
  if (parsed[0] < 1) return false;
  return parsed[1] >= 2;
}

function assetMap(release) {
  const assets = {};
  for (const asset of release.assets || []) {
    if (asset && asset.name) assets[asset.name] = asset;
  }
  return assets;
}

function normalizeRelease(release) {
  const version = parseVersion(release.tag_name || release.name || "");
  if (!version || release.draft) return null;
  const assets = assetMap(release);
  return {
    version: version.join("."),
    tag: release.tag_name,
    url: release.html_url || RELEASES_LATEST_URL,
    prerelease: Boolean(release.prerelease),
    ota: supportsOta(version.join(".")),
    app: assets[APP_BIN_NAME] || null,
    full: assets[FULL_BIN_NAME] || null,
  };
}

async function githubJson(url) {
  const response = await fetch(url, {
    cache: "no-store",
    headers: { Accept: "application/vnd.github+json" },
  });
  if (!response.ok) return null;
  return response.json();
}

/**
 * Fetch the latest published firmware version from GitHub Releases.
 * @returns {Promise<{ version: string, url: string } | null>}
 */
export async function fetchLatestFirmware() {
  const data = await githubJson(`${RELEASES_API_URL}/latest`);
  if (!data) return null;
  const version =
    data && typeof data.tag_name === "string" ? data.tag_name : "";
  if (!parseVersion(version)) return null;
  return {
    version: version.replace(/^v/i, ""),
    url: (data && data.html_url) || RELEASES_LATEST_URL,
  };
}

/**
 * List published GitHub firmware releases, newest first.
 * @returns {Promise<Array<object>>}
 */
export async function fetchFirmwareReleases() {
  const data = await githubJson(`${RELEASES_API_URL}?per_page=30`);
  if (!Array.isArray(data)) return [];
  return data.map(normalizeRelease).filter(Boolean);
}

/**
 * Download a GitHub release asset as bytes.
 * @param {{ browser_download_url?: string, url?: string }} asset
 * @returns {Promise<Uint8Array>}
 */
export async function downloadAsset(asset) {
  const urls = [];
  if (asset && asset.url) urls.push(asset.url);
  if (asset && asset.browser_download_url)
    urls.push(asset.browser_download_url);
  if (!urls.length) throw new Error("Release asset is missing a download URL");
  let lastError = "Download failed";
  for (const url of urls) {
    try {
      const response = await fetch(url, {
        cache: "no-store",
        headers: {
          Accept: "application/octet-stream",
        },
      });
      if (!response.ok) {
        lastError = `Download failed (${response.status})`;
        continue;
      }
      return new Uint8Array(await response.arrayBuffer());
    } catch (err) {
      lastError = err.message || "Download failed";
    }
  }
  throw new Error(lastError);
}

/**
 * SHA-256 of a firmware image.
 * @param {Uint8Array} bytes
 * @returns {Promise<Uint8Array>}
 */
export async function sha256Bytes(bytes) {
  const digest = await crypto.subtle.digest("SHA-256", bytes);
  return new Uint8Array(digest);
}

/**
 * Compare a GitHub asset digest with a local SHA-256 when GitHub provides one.
 * @param {Uint8Array} sha
 * @param {string | undefined} digest
 * @returns {boolean}
 */
export function digestMatches(sha, digest) {
  if (!digest || typeof digest !== "string" || !digest.startsWith("sha256:")) {
    return true;
  }
  const hex = [...sha].map((b) => b.toString(16).padStart(2, "0")).join("");
  return hex === digest.slice(7).toLowerCase();
}
