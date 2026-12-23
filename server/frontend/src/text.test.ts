// SPDX-License-Identifier: MPL-2.0
import { expect, test } from "vitest";
import { counted } from "./text";

test("counted", () => {
  expect(counted(1, "failed sensor")).toBe("1 failed sensor");
  expect(counted(2, "crowded room")).toBe("2 crowded rooms");
});
