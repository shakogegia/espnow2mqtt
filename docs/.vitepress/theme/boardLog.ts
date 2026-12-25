// The log of a board, as it comes over USB, without anything that people shouldn't post in public.

/** Hides what ESPHome marks as secret, the names of networks, and the addresses of access points. */
export function cleanLine(line: string, secrets: string[]): string {
  let clean = line
    .replace(/\x1b\[5m.*?(\x1b\[6m|$)/g, '[hidden]')
    .replace(/\x1b\[[\d;]*[A-Za-z]/g, '')
    .replace(/ssid='.*?'(?= |$)/gi, "ssid='[hidden]'")
    .replace(/(\]: +- )'.*?' /, "$1'[hidden]' ")
    .replace(/(Loaded settings: ).*/, '$1[hidden]')
    .replace(/\b(?:[\da-f]{2}:){5}[\da-f]{2}\b/gi, '[hidden]')
  for (const secret of secrets) {
    // A very short name would hide parts of other words.
    if (secret.length > 2) clean = clean.replaceAll(secret, '[hidden]')
  }
  return clean.trimEnd()
}

/** Why the board last lost or didn't get a connection, in the words of its log. */
export function lastReason(lines: string[]): string | undefined {
  for (const line of [...lines].reverse()) {
    const reason = /reason='(.*?)'/.exec(line)?.[1]
    if (reason) return reason
  }
}

/** How often a router refused the board, which it does with a wrong password: the first reason is for WPA3, the others for WPA2. */
export function refusals(lines: string[]): number {
  return lines.filter((line) => /reason='(Authentication Failed|4-Way Handshake Timeout|Handshake Failed)'/.test(line)).length
}

/** Takes the bytes from the board, and calls `onLine` with each line of the log. Improv messages are left out. */
export function logReader(onLine: (line: string) => void) {
  const decoder = new TextDecoder()
  let rest = ''
  return (bytes: Uint8Array) => {
    const lines = (rest + decoder.decode(bytes, { stream: true })).split('\n')
    rest = lines.pop()!
    for (const line of lines) {
      // Only colors, tabs and line ends belong in a log.
      if (line.trim() && !line.includes('IMPROV') && !/[\x00-\x08\x0e-\x1a\x1c-\x1f\ufffd]/.test(line)) onLine(line)
    }
  }
}
