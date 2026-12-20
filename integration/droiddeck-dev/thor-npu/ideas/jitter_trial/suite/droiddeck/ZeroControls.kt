@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package com.droiddeck.launcher.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.droiddeck.launcher.session.zero.*

@Composable
internal fun ZeroButton(
    text: String,
    modifier: Modifier = Modifier,
    chosen: Boolean = false,
    enabled: Boolean = true,
    compact: Boolean = false,
    onClick: () -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    var focus by remember { mutableStateOf(false) }
    val fill = if (chosen) colors.primary else colors.surfaceVariant
    val ink = if (chosen) colors.onPrimary else colors.onSurface
    Surface(
        onClick = onClick,
        enabled = enabled,
        color = fill,
        contentColor = if (enabled || chosen) ink else colors.onSurfaceVariant.copy(alpha = 0.6f),
        border = when {
            focus -> BorderStroke(3.dp, if (chosen) ink else colors.primary)
            chosen -> null
            else -> BorderStroke(1.dp, colors.onSurface.copy(alpha = 0.11f))
        },
        shape = RoundedCornerShape(12.dp),
        modifier = modifier.heightIn(min = if (compact) 42.dp else 48.dp)
            .controllerConfirm(enabled, onClick)
            .onFocusChanged { focus = it.isFocused }
            .semantics { selected = chosen; role = Role.Button },
    ) {
        Box(Modifier.padding(horizontal = if (compact) 5.dp else 14.dp, vertical = 9.dp),
            contentAlignment = Alignment.Center) {
            Text(text, fontSize = if (compact) 13.sp else 14.sp,
                fontWeight = if (chosen) FontWeight.Bold else FontWeight.Medium, lineHeight = 18.sp)
        }
    }
}

@Composable
internal fun ZeroNote(text: String, emphasis: Boolean = false) {
    val colors = MaterialTheme.colorScheme
    Text(text, color = if (emphasis) colors.primary else colors.onSurfaceVariant,
        fontSize = 14.sp, lineHeight = 20.sp, fontWeight = if (emphasis) FontWeight.Medium else FontWeight.Normal)
}

@Composable
internal fun ZeroSection(title: String, content: @Composable ColumnScope.() -> Unit) {
    Surface(color = MaterialTheme.colorScheme.surface, shape = RoundedCornerShape(16.dp)) {
        Column(Modifier.fillMaxWidth().padding(15.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text(title, fontSize = 17.sp, fontWeight = FontWeight.SemiBold)
            content()
        }
    }
}

@Composable
internal fun ZeroOptions(content: @Composable FlowRowScope.() -> Unit) {
    FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(7.dp),
        verticalArrangement = Arrangement.spacedBy(7.dp), content = content)
}

@Composable
internal fun ZeroControls(
    ui: ZeroUi?,
    close: () -> Unit,
    initialPage: ZeroPage = ZeroPage.PROFILES,
    retry: (() -> Unit)? = null,
    send: (ZeroAction) -> Unit,
) {
    val issue = ui?.view?.issue
    val snap = ui?.view?.takeIf { issue == null }?.snapshot
    val title = snap?.session?.scope
    var page by rememberSaveable { mutableStateOf(initialPage) }
    var personal by remember(snap?.session) { mutableStateOf(title != null) }
    val target = if (personal && title != null) ZeroTarget.TITLE else ZeroTarget.GENERAL
    val selection = snap?.selection(target)
    val readable = snap != null && snap.source(target) !in snap.unreadable
    val colors = MaterialTheme.colorScheme
    val navigation = ZeroPage.entries
    fun step(n: Int) {
        if (snap != null) page = navigation[(page.ordinal + n + navigation.size) % navigation.size]
    }

    SolidSurfaces {
        Surface(Modifier.widthIn(max = 1000.dp).heightIn(max = 850.dp).fillMaxSize()
            .controllerBack(close).bumpers({ step(-1) }, { step(1) }),
            color = colors.background, contentColor = colors.onBackground, shape = RoundedCornerShape(20.dp)) {
            BoxWithConstraints(Modifier.padding(horizontal = 14.dp, vertical = 10.dp)) {
                val wide = maxWidth >= 660.dp && maxHeight >= 300.dp
                Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    // A settings read can finish between pointer down and up.
                    // Keep Close at the same composition site and top corner.
                    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        Column(Modifier.weight(1f)) {
                            Text(if (issue == null) "Zero Lab" else "Zero Lab unavailable",
                                fontWeight = FontWeight.Bold, fontSize = 21.sp)
                            if (selection != null) {
                                Text(if (readable) ZeroSummary.selection(selection) else "Saved profile unavailable",
                                    fontSize = 14.sp, color = colors.onSurfaceVariant,
                                    maxLines = 2, overflow = TextOverflow.Ellipsis)
                            }
                        }
                        ZeroButton("Close", onClick = close)
                    }
                    if (ui == null || snap == null || selection == null) {
                        Column(Modifier.verticalScroll(rememberScrollState()),
                            verticalArrangement = Arrangement.spacedBy(14.dp)) {
                            when {
                                issue != null -> Text(issue.message)
                                retry == null -> Text("Loading Zero settings…")
                                else -> {
                                    Text("Could not load Zero settings")
                                    ZeroButton("Retry", onClick = retry)
                                }
                            }
                        }
                        return@Column
                    }

                    var pending by remember(snap, target) { mutableStateOf<ZeroAction.Save?>(null) }
                    // A local callable reference can compare equal after the selected profile
                    // or scope changes. Keep the exact displayed snapshot on each new click.
                    val request: (ZeroAction.Save) -> Unit = remember(snap, target, send) {
                        { action -> if (snap.needsConfirmation(action.target)) pending = action else send(action) }
                    }
                    val save: (ZeroSettings?) -> Unit = remember(target, request) {
                        { value -> request(ZeroAction.Save(target, value)) }
                    }

                    if (!wide) Row(horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                        for (item in navigation) {
                            ZeroButton(item.label, Modifier.weight(1f), page == item, compact = true) { page = item }
                        }
                    }
                    Row(Modifier.weight(1f), horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                        if (wide) Column(Modifier.width(146.dp).verticalScroll(rememberScrollState()),
                            verticalArrangement = Arrangement.spacedBy(8.dp)) {
                            for (item in navigation) {
                                ZeroButton(item.label, Modifier.fillMaxWidth(), page == item) { page = item }
                            }
                            Spacer(Modifier.height(4.dp))
                            ZeroNote("LB / RB  ·  pages\nA  ·  select\nB  ·  back")
                        }
                        key(page, snap.session) {
                            Column(Modifier.weight(1f).fillMaxHeight().verticalScroll(rememberScrollState()),
                                verticalArrangement = Arrangement.spacedBy(10.dp)) {
                                if (page != ZeroPage.CHECKS && title != null) {
                                    val name = if (title.desktop) "Desktop" else "This game"
                                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                        ZeroButton(name, Modifier.weight(1f), personal, !ui.busy) { personal = true }
                                        ZeroButton("General", Modifier.weight(1f), !personal, !ui.busy) { personal = false }
                                    }
                                    if (personal && snap.hasOverride && ZeroTarget.GENERAL in snap.unreadable) {
                                        ZeroNote("Repair General before removing these settings.")
                                    } else if (personal && snap.hasOverride) {
                                        ZeroButton("Use general settings", enabled = !ui.busy) { save(null) }
                                    } else if (personal && readable) {
                                        ZeroNote("Following general settings. Your next change applies only here.")
                                    } else if (snap.hasOverride) {
                                        ZeroNote("This session has its own settings. General changes apply to other games.")
                                    }
                                }
                                ZeroWarnings(ui, selection, target)
                                if (!readable && (page == ZeroPage.IMAGE || page == ZeroPage.FRAMES)) {
                                    ZeroButton("Choose a profile", enabled = !ui.busy) { page = ZeroPage.PROFILES }
                                } else when (page) {
                                    ZeroPage.PROFILES -> ZeroProfilesPage(ui, selection, readable, save,
                                        saveSlot = { slot -> request(ZeroAction.Save(slot, selection)) },
                                        navigate = { page = it })
                                    ZeroPage.IMAGE -> ZeroImagePage(ui, selection, save)
                                    ZeroPage.FRAMES -> ZeroFramesPage(ui, selection, save)
                                    ZeroPage.CHECKS -> ZeroChecksPage(ui, send)
                                }
                                Spacer(Modifier.height(5.dp))
                            }
                        }
                    }
                    ui.message?.let { ZeroNote(it, emphasis = true) }
                    pending?.let { action ->
                        ZeroReplacement(action, snap, ui.busy,
                            cancel = { pending = null },
                            confirm = {
                                pending = null
                                send(action.copy(replace = true))
                            })
                    }
                }
            }
        }
    }
}

@Composable
private fun ZeroReplacement(action: ZeroAction.Save, snapshot: ZeroSnapshot, busy: Boolean,
                            cancel: () -> Unit, confirm: () -> Unit) {
    val label = when (action.target) {
        ZeroTarget.GENERAL -> "general settings"
        ZeroTarget.TITLE -> if (snapshot.session.scope?.desktop == true) "desktop settings" else "this game's settings"
        else -> "comparison ${action.target.name}"
    }
    val removing = action.settings == null
    val description = buildString {
        if (action.target in snapshot.unreadable)
            append("This version can't read the saved profile. A newer build may still open it. ")
        if (action.settings == null) append("Discard the saved profile and follow General?")
        else append("Save ${ZeroSummary.selection(action.settings)} in its place?")
    }
    GlideAlertDialog(onDismissRequest = cancel,
        title = { Text(if (removing) "Remove $label?" else "Replace $label?") },
        text = { Text(description) },
        confirmButton = { TextButton(enabled = !busy, onClick = confirm) { Text(if (removing) "Remove" else "Replace") } },
        dismissButton = { TextButton(onClick = cancel) { Text("Cancel") } })
}

@Composable
private fun ZeroWarnings(ui: ZeroUi, s: ZeroSettings, target: ZeroTarget) {
    val snapshot = ui.view.snapshot
    if (ui.view.paused && (s.sr != "off" || s.forcedGeneration))
        ZeroNote("Zero is paused. Return to the game to resume upscaling and frame generation.")
    val warnings = buildList {
        val source = snapshot.source(target)
        if (source in snapshot.unreadable) {
            if (source != target) {
                val here = if (snapshot.session.scope?.desktop == true) "the desktop" else "this game"
                add("This version can't read General. Select General to replace it, or choose a profile for $here only.")
            } else add("This version can't read the saved profile. Pick a preset or apply A or B to review a replacement.")
        } else if (snapshot.active in snapshot.unreadable)
            add("The active profile can't be read. Select it to review a replacement.")
        if (source in snapshot.retiredPattern)
            add("Jitter was disabled because the old pattern could not be reconstructed. Select a four-phase pattern in Image.")
        if (s.usesNpu && !ui.view.ready)
            add("NPU access unavailable. The saved profile is paused. Choose a GPU profile to run on the GPU.")
        when (ui.view.notice) {
            ZeroNotice.ASSET_ERROR -> add("Zero could not start. Check the installed runtime and restart DroidDeck.")
            ZeroNotice.REFRESH_ERROR -> add("Game settings could not be confirmed. Check for conflicting Vulkan layer overrides, then restart the game.")
            else -> Unit
        }
        if (s[ZeroKey.LAYER] == "never" && (s.requestsJitter || s[ZeroKey.CAP] != "0"))
            add("Vulkan layer omitted. Jitter and the Zero frame cap are inactive.")
        if (!ui.view.paused && snapshot.session.running && s.wantsLayer && !ui.view.layerPublished && ui.live.layer == null)
            add("Restart the game to load the Vulkan layer for jitter or pacing.")
    }
    for (message in warnings) {
        Text(message, color = MaterialTheme.colorScheme.error, fontSize = 14.sp, lineHeight = 20.sp)
    }
}
