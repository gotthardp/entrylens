// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.nfc

/** The byte at [i] as an unsigned number. */
internal fun ByteArray.u8(i: Int): Int = this[i].toInt() and 0xFF
