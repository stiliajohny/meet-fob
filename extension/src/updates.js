/** GitHub release checks for Meet Fob firmware. */

export const RELEASES_API_URL =
  "https://api.github.com/repos/stiliajohny/meet-fob/releases/latest";
export const RELEASES_LATEST_URL =
  "https://github.com/stiliajohny/meet-fob/releases/latest";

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
 * Fetch the latest published firmware version from GitHub Releases.
 * Uses the GitHub API so the helper is not blocked by asset CORS.
 * @returns {Promise<{ version: string, url: string } | null>}
 */
export async function fetchLatestFirmware() {
  const response = await fetch(RELEASES_API_URL, {
    cache: "no-store",
    headers: { Accept: "application/vnd.github+json" },
  });
  if (!response.ok) return null;
  const data = await response.json();
  const version = data && typeof data.tag_name === "string" ? data.tag_name : "";
  if (!parseVersion(version)) return null;
  return {
    version: version.replace(/^v/i, ""),
    url: (data && data.html_url) || RELEASES_LATEST_URL,
  };
}
