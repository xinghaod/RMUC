import QtQuick 2.15
import QtQuick.Layouts 1.15

/**
 * @file CaptureProgressBar.qml
 * @brief 占点进度提示：任意阵地正在被夺取时，在指挥屏顶部显示进度条。
 *
 * 数据来自 GameData.controlPointStates（ControlPointModel::states()）：
 *   { id, name, kind(base/outpost), side(ownerSide), controller, control(full/temporary/none), progress 0~1 }
 */
Item {
    id: root

    readonly property var states: typeof gameData !== "undefined" && gameData
                                 ? (gameData.controlPointStates || []) : []

    /// 正在被夺取的点（进度 > 0 且未满）
    readonly property var capturing: {
        var out = []
        for (var i = 0; i < states.length; ++i) {
            var p = states[i]
            var pr = Number(p.progress || 0)
            if (pr > 0.01 && pr < 0.999)
                out.push(p)
        }
        return out
    }

    visible: capturing.length > 0
    implicitHeight: visible ? 46 : 0

    Row {
        anchors.centerIn: parent
        spacing: 10

        Repeater {
            model: root.capturing

            Rectangle {
                width: 190
                height: 40
                radius: 4
                color: Qt.rgba(0.04, 0.06, 0.09, 0.86)
                border.width: 1
                // 正在夺取的一方颜色：controller 为 0 说明红方在守，蓝方在夺
                border.color: Number(modelData.controller) === 0 ? "#4D8CFF" : "#FF4D4F"

                Column {
                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 4

                    Row {
                        spacing: 6

                        Text {
                            text: (Number(modelData.side) === 0 ? "红" : "蓝")
                                  + (String(modelData.kind) === "base" ? "基地" : "前哨")
                            color: "#E8EFF6"
                            font.pixelSize: 11
                            font.bold: true
                        }

                        Text {
                            text: (Number(modelData.controller) === 0 ? "蓝方占领中 " : "红方占领中 ")
                                  + Math.round(Number(modelData.progress || 0) * 100) + "%"
                            color: Number(modelData.controller) === 0 ? "#9FD0FF" : "#FF9A9A"
                            font.pixelSize: 11
                            font.bold: true
                        }
                    }

                    Rectangle {
                        width: parent.width
                        height: 7
                        radius: 3
                        color: "#1B2530"

                        Rectangle {
                            height: parent.height
                            radius: 3
                            color: Number(modelData.controller) === 0 ? "#4D8CFF" : "#FF4D4F"
                            width: parent.width * Math.max(0, Math.min(1, Number(modelData.progress || 0)))
                        }
                    }
                }

                // 进度过半时闪烁提示
                SequentialAnimation on opacity {
                    running: Number(modelData.progress || 0) > 0.5
                    loops: Animation.Infinite
                    NumberAnimation { from: 1.0; to: 0.75; duration: 420 }
                    NumberAnimation { from: 0.75; to: 1.0; duration: 420 }
                }
            }
        }
    }
}
