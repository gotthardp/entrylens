// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens

import android.content.res.Resources
import androidx.annotation.PluralsRes
import androidx.annotation.StringRes

/** A text for the user, chosen where the resources are not at hand; the screens resolve it. */
sealed interface UiText {
    /** From strings.xml; the arguments may be [UiText]s themselves. */
    data class Resource(@StringRes val id: Int, val args: List<Any>) : UiText

    /** From strings.xml, in the form for [count], which is also its argument. */
    data class Plural(@PluralsRes val id: Int, val count: Int) : UiText

    /** Not the app's text: the server's error message. */
    data class Plain(val text: String) : UiText
}

fun uiText(@StringRes id: Int, vararg args: Any): UiText = UiText.Resource(id, args.toList())

fun UiText.resolve(resources: Resources): String = when (this) {
    is UiText.Resource -> {
        val resolved = args.map { if (it is UiText) it.resolve(resources) else it }
        resources.getString(id, *resolved.toTypedArray())
    }
    is UiText.Plural -> resources.getQuantityString(id, count, count)
    is UiText.Plain -> text
}
