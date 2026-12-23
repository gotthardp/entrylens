// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens

import java.io.File
import java.util.Locale
import javax.xml.parsers.DocumentBuilderFactory
import org.w3c.dom.Element

/** The texts of strings.xml as the user reads them, without Android's resources. */
private object Strings {
    private val root = DocumentBuilderFactory.newInstance().newDocumentBuilder()
        .parse(File("src/main/res/values/strings.xml")).documentElement

    private fun elements(parent: Element, tag: String) =
        parent.getElementsByTagName(tag).let { n -> (0 until n.length).map { n.item(it) as Element } }

    private fun text(e: Element) = e.textContent.replace("\\'", "'").replace("\\\"", "\"")

    val strings = elements(root, "string").associate { it.getAttribute("name") to text(it) }
    val plurals = elements(root, "plurals").associate { p ->
        p.getAttribute("name") to elements(p, "item").associate { it.getAttribute("quantity") to text(it) }
    }

    fun name(resources: Class<*>, id: Int) = resources.fields.first { it.getInt(null) == id }.name
}

fun UiText.english(): String = when (this) {
    is UiText.Resource -> {
        val format = Strings.strings.getValue(Strings.name(R.string::class.java, id))
        val values = args.map { if (it is UiText) it.english() else it }
        if (values.isEmpty()) format else format.format(Locale.ENGLISH, *values.toTypedArray())
    }
    is UiText.Plural -> {
        val forms = Strings.plurals.getValue(Strings.name(R.plurals::class.java, id))
        forms.getValue(if (count == 1) "one" else "other").format(Locale.ENGLISH, count)
    }
    is UiText.Plain -> text
}
