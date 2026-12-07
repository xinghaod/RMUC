import QtQuick 2.15
import QtQuick.Layouts 1.15

/**
 * @file SentryModePanel.qml
 * @brief 哨兵操作模式选择（手册 5.7.2）：三分钟准备阶段内由指挥手选择自动/半自动，
 *        未选择则比赛中默认自动控制。
 */
Item {
    id: root

    readonly property var gd: typeof gameData !== "undefined" ? gameData : null
    readonly property bool chosen: gd ? Boolean(gd.sentryModeChosen) : false
    readonly property int mode: gd ? Number(gd.sentryMode || 0) : 0

    signal closed()

    visible: false
    anchors.fill: parent
    z: 500

    property real shownAt: 0

    function open() {
        if (root.chosen)      // 已锁定，不再允许修改
            return
        shownAt = Date.now()
        visible = true
    }

    /// 弹窗刚出现的 400ms 内忽略点击，避免启动瞬间的杂散鼠标事件直接定下模式
    function clickReady() {
        return Date.now() - shownAt > 400
    }
    function close() { visible = false; root.closed() }

    // 遮罩
    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, 0.62)
        MouseArea { anchors.fill: parent }
    }

    Rectangle {
        anchors.centerIn: parent
        width: 560
        height: 300
        radius: 8
        color: "#0D1622"
        border.width: 1
        border.color: "#2E4A66"

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 22
            spacing: 14

            Text {
                Layout.alignment: Qt.AlignHCenter
                text: "选择哨兵机器人操作方式"
                color: "#FFFFFF"
                font.pixelSize: 20
                font.bold: true
            }

            Text {
                Layout.alignment: Qt.AlignHCenter
                text: "准备阶段结束前可选择，未选择则比赛中默认为自动控制"
                color: "#7D8FA3"
                font.pixelSize: 12
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 16

                // 自动控制
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    radius: 6
                    color: (root.gd && Number(root.gd.sentryMode) === 0) ? "#12301E" : "#101A26"
                    border.width: 2
                    border.color: (root.gd && Number(root.gd.sentryMode) === 0) ? "#5FD3A0" : "#22303F"

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 6

                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: "自动控制"
                            color: "#7ED957"
                            font.pixelSize: 17
                            font.bold: true
                        }

                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            horizontalAlignment: Text.AlignHCenter
                            text: "血量 400 · 热量 260\n冷却 30/s · 功率 100W"
                            color: "#A8BCD0"
                            font.pixelSize: 12
                        }

                        Item { Layout.fillHeight: true }

                        Rectangle {
                            Layout.fillWidth: true
                            height: 34
                            radius: 4
                            color: autoMa.pressed ? "#1B4A32" : "#153A28"
                            border.width: 1
                            border.color: "#2E7A55"

                            Text {
                                anchors.centerIn: parent
                                text: "选自动"
                                color: "#CFF5E0"
                                font.pixelSize: 13
                                font.bold: true
                            }

                            MouseArea {
                                id: autoMa
                                anchors.fill: parent
                                onClicked: {
                                    if (!root.clickReady())
                                        return
                                    if (root.gd) root.gd.setSentryMode(0)
                                    root.close()
                                }
                            }
                        }
                    }
                }

                // 半自动控制
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    radius: 6
                    color: (root.gd && Number(root.gd.sentryMode) === 1) ? "#33270F" : "#101A26"
                    border.width: 2
                    border.color: (root.gd && Number(root.gd.sentryMode) === 1) ? "#FFD166" : "#22303F"

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 6

                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: "半自动控制"
                            color: "#FFD166"
                            font.pixelSize: 17
                            font.bold: true
                        }

                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            horizontalAlignment: Text.AlignHCenter
                            text: "血量 200 · 热量 100\n冷却 10/s · 功率 60W"
                            color: "#C8B48A"
                            font.pixelSize: 12
                        }

                        Item { Layout.fillHeight: true }

                        Rectangle {
                            Layout.fillWidth: true
                            height: 34
                            radius: 4
                            color: halfMa.pressed ? "#4A3A16" : "#33270F"
                            border.width: 1
                            border.color: "#7A5E22"

                            Text {
                                anchors.centerIn: parent
                                text: "选半自动"
                                color: "#FFE7B0"
                                font.pixelSize: 13
                                font.bold: true
                            }

                            MouseArea {
                                id: halfMa
                                anchors.fill: parent
                                onClicked: {
                                    if (!root.clickReady())
                                        return
                                    if (root.gd) root.gd.setSentryMode(1)
                                    root.close()
                                }
                            }
                        }
                    }
                }
            }

            Text {
                id: lockedTip
                Layout.alignment: Qt.AlignHCenter
                text: "选择后不可更改，请慎重"
                color: "#E0A03B"
                font.pixelSize: 11
            }
        }
    }
}
