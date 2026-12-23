// SPDX-License-Identifier: MPL-2.0
/** "1 failed sensor", "2 failed sensors". */
export function counted(count: number, noun: string): string {
  return `${count} ${noun}${count === 1 ? "" : "s"}`;
}
