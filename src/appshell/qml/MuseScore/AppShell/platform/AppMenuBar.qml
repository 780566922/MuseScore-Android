/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
import QtQuick

import Muse.Ui
import Muse.UiComponents
import MuseScore.AppShell

ListView {
    id: root

    height: Math.max(1,contentItem.childrenRect.height)
    width: contentWidth

    property alias appWindow: appMenuModel.appWindow

    orientation: Qt.Horizontal

    interactive: false

    model: appMenuModel

    function openedArea(menuLoader) {
        if (menuLoader.isMenuOpened) {
            if (menuLoader.menu.subMenuLoader && menuLoader.menu.subMenuLoader.isMenuOpened)
                return openedArea(menuLoader.menu.subMenuLoader)
            return Qt.rect(menuLoader.menu.x, menuLoader.menu.y, menuLoader.menu.width, menuLoader.menu.height)
        }
        return Qt.rect(0, 0, 0, 0)
    }

    AppMenuModel {
        id: appMenuModel

        appMenuAreaRect: Qt.rect(root.x, root.y, root.width, root.height)
        openedMenuAreaRect: openedArea(menuLoader)

        onOpenMenuRequested: function(menuId, byHover) {
            prv.openMenu(menuId, byHover)
        }

        onCloseOpenedMenuRequested: {
            menuLoader.close()
        }

        onNavigateWithSymbolRequested: function(symbol) {
            if (menuLoader.isMenuOpened) {
                menuLoader.menu.navigateWithSymbolRequested(symbol, appMenuModel)
            }
        }
    }

    Connections {
        target: menuLoader.menu

        // On touch screens the open menu window consumes the tap on a sibling
        // menu button and would close itself. Switch the open menu to that
        // sibling in place instead, and swallow the duplicate click from the
        // same touch.
        function onPressOutsideParent(globalPos) {
            if (!menuLoader.isMenuOpened) {
                return
            }
            for (var i = 0; i < root.count; ++i) {
                var item = root.itemAtIndex(i) as FlatButton
                if (!Boolean(item)) {
                    continue
                }
                var localPos = item.mapFromGlobal(globalPos)
                if (localPos.x >= 0 && localPos.y >= 0 && localPos.x <= item.width && localPos.y <= item.height) {
                    if (item.menuId !== menuLoader.menuId) {
                        // Keep the popup open and swap its content to the tapped
                        // sibling menu. Recreating it drops the next touch on Android.
                        menuLoader.menu.suppressNextCloseOnPressOutside()
                        prv.openMenu(item.menuId, false)
                        prv.noteSwitched(item.menuId)
                    }
                    break
                }
            }
        }
    }

    AccessibleItem {
        id: panelAccessibleInfo

        visualItem: root
        role: MUAccessible.Panel
        name: qsTrc("appshell", "Application menu")
    }

    Component.onCompleted: {
        appMenuModel.load()
    }

    QtObject {
        id: prv

        property var openedMenu: null
        property bool needRestoreNavigationAfterClose: false
        property string lastOpenedMenuId: ""
        property bool openedByHover: false
        property string pendingMenuId: ""
        property string switchedMenuId: ""
        property double switchedAt: 0

        function noteSwitched(menuId) {
            switchedMenuId = menuId
            switchedAt = Date.now()
        }

        function findItem(menuId) {
            for (var i = 0; i < root.count; ++i) {
                var item = root.itemAtIndex(i) as FlatButton
                if (Boolean(item) && item.menuId === menuId) {
                    return item
                }
            }
            return null
        }

        function showMenu(item, menuId, byHover) {
            needRestoreNavigationAfterClose = true
            lastOpenedMenuId = menuId
            openedByHover = Boolean(byHover)
            menuLoader.menuId = menuId
            menuLoader.parent = item
            menuLoader.accessibleName = item.title

            Qt.callLater(menuLoader.open, item.item.subitems)
        }

        function openMenu(menuId, byHover) {
            if (!byHover && menuId === switchedMenuId) {
                switchedMenuId = ""
                if (Date.now() - switchedAt < 500) {
                    return
                }
            }
            var item = findItem(menuId)
            if (!item) {
                return
            }

            if (!byHover && menuLoader.isMenuOpened && menuLoader.parent === item) {
                // A touch press synthesizes hover before click. When that
                // hover opened this very menu, the following click must keep
                // it open instead of closing it and reopening on the next tap.
                if (openedByHover) {
                    openedByHover = false
                    return
                }
                menuLoader.close()
                return
            }

            if (menuLoader.isMenuOpened) {
                // Keep the same popup window and just point it at the sibling
                // menu; closing and recreating it makes the next touch be lost
                // on Android. Fall back to close/reopen if the menu is not open.
                lastOpenedMenuId = menuId
                openedByHover = Boolean(byHover)
                menuLoader.menuId = menuId
                menuLoader.parent = item
                menuLoader.accessibleName = item.title
                if (menuLoader.switchMenu(item, item.item.subitems)) {
                    appMenuModel.openedMenuId = menuId
                    return
                }
                pendingMenuId = menuId
                menuLoader.close()
                return
            }

            showMenu(item, menuId, byHover)
        }

        function hasNavigatedItem() {
            return appMenuModel.highlightedMenuId !== ""
        }
    }

    delegate: FlatButton {
        id: radioButtonDelegate

        required property MenuItem item
        required property int index

        property string menuId: Boolean(item) ? item.id : ""
        property string title: Boolean(item) ? item.title : ""
        property string titleWithMnemonicUnderline: Boolean(item) ? item.titleWithMnemonicUnderline : ""

        property bool isMenuOpened: menuLoader.isMenuOpened && menuLoader.parent === this
        property bool highlight: appMenuModel.highlightedMenuId === menuId

        buttonType: FlatButton.TextOnly
        isNarrow: true
        margins: 8
        drawFocusBorderInsideRect: true

        transparent: !isMenuOpened
        accentButton: isMenuOpened

        navigation.accessible.ignored: true

        AccessibleItem {
            id: accessibleInfo

            accessibleParent: panelAccessibleInfo
            visualItem: radioButtonDelegate
            role: MUAccessible.Button
            name: radioButtonDelegate.title

            property bool active: radioButtonDelegate.highlight && !radioButtonDelegate.isMenuOpened
            onActiveChanged: {
                if (active) {
                    forceActiveFocus()
                    accessibleInfo.readInfo()
                } else {
                    accessibleInfo.resetFocus()
                }
            }

            function readInfo() {
                accessibleInfo.ignored = false
                accessibleInfo.focused = true
            }

            function resetFocus() {
                accessibleInfo.focused = false
                accessibleInfo.ignored = true
            }
        }

        contentItem: StyledTextLabel {
            id: textLabel

            text: appMenuModel.isNavigationStarted ? radioButtonDelegate.titleWithMnemonicUnderline : radioButtonDelegate.title
            textFormat: Text.RichText
            font: ui.theme.defaultFont
        }

        backgroundItem: AppButtonBackground {
            mouseArea: radioButtonDelegate.mouseArea

            highlight: radioButtonDelegate.highlight

            color: radioButtonDelegate.normalColor
        }

        mouseArea.onHoveredChanged: {
            if (Qt.platform.os === "android") {
                return
            }
            if (!mouseArea.containsMouse) {
                return
            }

            if (menuLoader.isMenuOpened && menuLoader.parent !== this) {
                appMenuModel.openMenu(radioButtonDelegate.menuId, true)
            }
        }

        onClicked: {
            appMenuModel.openMenu(radioButtonDelegate.menuId, false)
        }
    }

    StyledMenuLoader {
        id: menuLoader

        property string menuId: ""
        property bool hasSiblingMenus: true

        onHandleMenuItem: function(itemId) {
            Qt.callLater(appMenuModel.handleMenuItem, itemId)
        }

        onOpenPrevMenu: {
            appMenuModel.openPrevMenu()
        }

        onOpenNextMenu: {
            appMenuModel.openNextMenu()
        }

        onOpened: {
            appMenuModel.openedMenuId = menuLoader.menuId
        }

        onClosed: {
            appMenuModel.openedMenuId = ""
            prv.openedByHover = false
            if (prv.pendingMenuId !== "") {
                var pendingId = prv.pendingMenuId
                prv.pendingMenuId = ""
                Qt.callLater(function() {
                    if (!menuLoader.isMenuOpened) {
                        var item = prv.findItem(pendingId)
                        if (item) {
                            prv.showMenu(item, pendingId, false)
                        }
                    }
                })
            }
        }
    }
}
