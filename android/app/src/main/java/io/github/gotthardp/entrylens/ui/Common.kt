// SPDX-License-Identifier: MPL-2.0
package io.github.gotthardp.entrylens.ui

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalResources
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.gotthardp.entrylens.R
import io.github.gotthardp.entrylens.UiText
import io.github.gotthardp.entrylens.net.Site
import io.github.gotthardp.entrylens.resolve

/* The text styles the screens share: labels, values and the hints below them. */

/** The text of a field's value: one size for all, a bit larger than the labels' (labelLarge, 14 sp). */
@Composable
internal fun valueStyle() = MaterialTheme.typography.titleMedium.copy(fontSize = 18.sp, lineHeight = 24.sp)

/** The title of every screen, with the site's name (or else the address) below. */
@Composable
internal fun Title(site: Site?, modifier: Modifier = Modifier) {
    Column(modifier) {
        Text(stringResource(R.string.app_name), style = MaterialTheme.typography.headlineMedium)
        if (site != null) Hint(site.name.ifEmpty { site.address })
    }
}

/**
 * A button over the whole width, with a second, smaller line for [note]; [outlined] when it is not
 * the main thing to do. Shaped like the text fields: Material's own buttons get rounder the higher
 * they are.
 */
@Composable
internal fun WideButton(
    text: String, onClick: () -> Unit, modifier: Modifier = Modifier,
    enabled: Boolean = true, outlined: Boolean = false, note: String? = null,
) {
    val size = modifier.fillMaxWidth().heightIn(min = 56.dp)
    val shape = MaterialTheme.shapes.extraSmall
    val padding = PaddingValues(horizontal = 12.dp, vertical = 8.dp) // so that a note fits on one line
    val label: @Composable RowScope.() -> Unit = {
        Column(horizontalAlignment = Alignment.CenterHorizontally) {
            Text(text, style = MaterialTheme.typography.titleMedium)
            if (note != null) Text(note, style = MaterialTheme.typography.bodySmall)
        }
    }
    if (outlined) OutlinedButton(onClick, size, enabled, shape, contentPadding = padding, content = label)
    else Button(onClick, size, enabled, shape, contentPadding = padding, content = label)
}

/** The text in the phone's language. */
@Composable
internal fun UiText.text(): String = resolve(LocalResources.current)

/** A label with its value and hints below it. */
@Composable
internal fun Field(label: String, content: @Composable () -> Unit) {
    Column {
        Text(label, style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
        content()
    }
}

/**
 * A line below a value: what it means or what to do; in red when something is wrong, else in a
 * lighter grey than the labels (onSurfaceVariant), so the two are not confused.
 */
@Composable
internal fun Hint(text: String, warning: Boolean = false) {
    Text(
        text, style = MaterialTheme.typography.bodyMedium,
        color = if (warning) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.outline,
    )
}
