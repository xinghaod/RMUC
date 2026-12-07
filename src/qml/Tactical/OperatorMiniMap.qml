import QtQuick 2.15

// 操作手视角的小地图：只画“判断局势”需要的东西，不放文字标签。
//  - 场地底图（等比铺满）
//  - 己方：实心圆 + 自身机器人带朝向箭头（高亮）
//  - 敌方：空心圆
//  - 4 个控制点：小方块，颜色=当前控制方（临时控制用半透明）
Item {
    id: root

    property var model: ({})
    property bool allyIsBlue: false
    property int selfRobotId: 0

    readonly property var robotMarkers: {
        var out = []
        var allies = (root.model && root.model.allyRobots) ? root.model.allyRobots : []
        for (var i = 0; i < allies.length; ++i) {
            var a = allies[i]
            var aRaw = Number(a.id !== undefined && Number(a.id) > 0 ? a.id
                              : (a.robotId !== undefined ? a.robotId : (a.number || 0)))
            var aSelf = root.selfRobotId > 0 && aRaw === root.selfRobotId
            out.push({ n: root.normNumber(a), x: Number(a.x || 0), y: Number(a.y || 0),
                       angle: Number(a.angle !== undefined ? a.angle : (a.yaw || 0)),
                       ally: true, self: aSelf })
        }
        var enemies = (root.model && root.model.enemyRobots) ? root.model.enemyRobots : []
        for (var j = 0; j < enemies.length; ++j) {
            var e = enemies[j]
            out.push({ n: root.normNumber(e), x: Number(e.x || 0), y: Number(e.y || 0),
                       angle: Number(e.angle !== undefined ? e.angle : (e.yaw || 0)),
                       ally: false, self: false })
        }
        return out
    }

    // 阵地 = 两个增益点构成（前哨阵地: 前哨站+中央高地；基地阵地: 基地+堡垒）
    readonly property var staticZones: [
        { id: "red_outpost",  kind: "outpost", side: 0,
          x1: 10.98 / 28.0, y1: 1.0 - 11.40 / 15.0, r1: 1.6,
          x2: 10.80 / 28.0, y2: 1.0 - 7.50 / 15.0,  r2: 1.5 },
        { id: "red_base",     kind: "base",    side: 0,
          x1: 2.41 / 28.0,  y1: 1.0 - 7.50 / 15.0,  r1: 1.5,
          x2: 6.57 / 28.0,  y2: 1.0 - 7.50 / 15.0,  r2: 1.4 },
        { id: "blue_outpost", kind: "outpost", side: 1,
          x1: 17.02 / 28.0, y1: 1.0 - 3.60 / 15.0,  r1: 1.6,
          x2: 17.20 / 28.0, y2: 1.0 - 7.50 / 15.0,  r2: 1.5 },
        { id: "blue_base",    kind: "base",    side: 1,
          x1: 25.59 / 28.0, y1: 1.0 - 7.50 / 15.0,  r1: 1.5,
          x2: 21.43 / 28.0, y2: 1.0 - 7.50 / 15.0,  r2: 1.4 }
    ]

    // 从占点状态里查该阵地的 controller / control
    function zoneState(id) {
        var list = (root.model && root.model.controlPoints) ? root.model.controlPoints : []
        for (var i = 0; i < list.length; ++i) {
            if (String(list[i].id || "") === id)
                return { controller: Number(list[i].controller !== undefined ? list[i].controller : -1),
                         control: String(list[i].control || "full") }
        }
        return { controller: -1, control: "full" }
    }

    function normNumber(r) {
        if (!r)
            return 0
        var raw = (r.id !== undefined && Number(r.id) > 0) ? Number(r.id)
                : (r.robotId !== undefined ? Number(r.robotId)
                : (r.number !== undefined ? Number(r.number) : 0))
        return raw > 100 ? raw - 100 : raw
    }

    readonly property color allyColor: allyIsBlue ? "#38bdf8" : "#ff4d4f"
    readonly property color enemyColor: allyIsBlue ? "#ff4d4f" : "#38bdf8"

    // 小圆形数字徽标（地图上的机器人编号）
    function drawBadge(ctx, cx, cy, num, color) {
        ctx.beginPath()
        ctx.arc(cx, cy, 6.5, 0, Math.PI * 2)
        ctx.fillStyle = color
        ctx.fill()
        ctx.strokeStyle = "rgba(255,255,255,0.9)"
        ctx.lineWidth = 1
        ctx.stroke()

        ctx.font = "bold 8px sans-serif"
        ctx.fillStyle = "#ffffff"
        ctx.textAlign = "center"
        ctx.textBaseline = "middle"
        ctx.fillText(String(num), cx, cy + 0.5)
        ctx.textAlign = "start"
        ctx.textBaseline = "alphabetic"
    }

    function robotScreenY(r) {
        return 1.0 - Number(r && r.y !== undefined ? r.y : 0)
    }

    Rectangle {
        anchors.fill: parent
        color: "#080d14"
    }

    Image {
        id: bg
        anchors.fill: parent
        anchors.margins: 2
        source: "qrc:/images/minimap_bg.png"
        fillMode: Image.PreserveAspectFit
        cache: true
    }

    Canvas {
        id: canvas
        anchors.fill: bg
        renderStrategy: Canvas.Immediate

        onPaint: {
            var ctx = getContext("2d")
            var w = width, h = height
            ctx.clearRect(0, 0, w, h)

            // --- 阵地：由两个增益点构成，按控制方着色，临时控制用虚线 ---
            var zones = root.staticZones
            for (var z = 0; z < zones.length; z++) {
                var zn = zones[z]
                var st = root.zoneState(zn.id)
                var zx1 = zn.x1 * w, zy1 = zn.y1 * h
                var zx2 = zn.x2 * w, zy2 = zn.y2 * h
                var zr1 = Math.max(9, (zn.r1 / 28.0) * w)
                var zr2 = Math.max(9, (zn.r2 / 28.0) * w)

                var zControl = st.controller
                var zControlled = (zControl === 0 || zControl === 1)
                var zCol = zControl === 0 ? "#ff5a50" : (zControl === 1 ? "#5a96ff" : "#7d8b9a")
                var zTemporary = (st.control === "temporary")

                ctx.save()

                // 连接两个增益点
                ctx.beginPath()
                ctx.moveTo(zx1, zy1)
                ctx.lineTo(zx2, zy2)
                ctx.lineCap = "round"
                ctx.lineWidth = zr1 + zr2
                ctx.strokeStyle = zCol
                ctx.globalAlpha = zControlled ? (zTemporary ? 0.10 : 0.16) : 0.05
                ctx.stroke()
                ctx.globalAlpha = 1.0

                var pts = [[zx1, zy1, zr1], [zx2, zy2, zr2]]
                for (var pi = 0; pi < pts.length; ++pi) {
                    var cx = pts[pi][0], cy = pts[pi][1], cr = pts[pi][2]
                    ctx.beginPath()
                    ctx.arc(cx, cy, cr, 0, Math.PI * 2)
                    if (zControlled) {
                        ctx.fillStyle = zCol
                        ctx.globalAlpha = zTemporary ? 0.10 : 0.18
                        ctx.fill()
                        ctx.globalAlpha = 1.0
                    }
                    ctx.strokeStyle = zCol
                    ctx.lineWidth = zControlled ? 1.6 : 1
                    ctx.globalAlpha = zControlled ? 1.0 : 0.55
                    if ((zTemporary || !zControlled) && ctx.setLineDash) ctx.setLineDash([5, 3])
                    else if (ctx.setLineDash) ctx.setLineDash([])
                    ctx.stroke()
                    ctx.globalAlpha = 1.0
                    if (ctx.setLineDash) ctx.setLineDash([])
                }

                ctx.restore()
            }

            // --- 敌方：圆点 + 数字徽标 ---
            var enemies = root.model.enemyRobots || []
            for (var e = 0; e < enemies.length; e++) {
                var er = enemies[e]
                var ex = er.x * w
                var ey = root.robotScreenY(er) * h
                ctx.beginPath()
                ctx.arc(ex, ey, 3.4, 0, Math.PI * 2)
                ctx.fillStyle = root.enemyColor
                ctx.fill()
                ctx.strokeStyle = "rgba(255,255,255,0.7)"
                ctx.lineWidth = 1
                ctx.stroke()

                var enumRaw = Number(er.id !== undefined ? er.id : (er.number !== undefined ? er.number : 0))
                var enum2 = enumRaw > 100 ? enumRaw - 100 : enumRaw

            }

            // --- 己方：实心圆，自身带朝向箭头 ---
            var allies = root.model.allyRobots || []
            for (var a = 0; a < allies.length; a++) {
                var ar = allies[a]
                var ax = ar.x * w
                var ay = root.robotScreenY(ar) * h
                var isSelf = root.selfRobotId > 0 && Number(ar.id) === root.selfRobotId
                ctx.beginPath()
                ctx.arc(ax, ay, isSelf ? 5 : 3.8, 0, Math.PI * 2)
                ctx.fillStyle = root.allyColor
                ctx.fill()
                // 编号徽标：和左侧列表对应
                var numRaw = Number(ar.id !== undefined ? ar.id : (ar.number !== undefined ? ar.number : 0))
                var num = numRaw > 100 ? numRaw - 100 : numRaw

            }
        }

        Connections {
            target: root
            function onModelChanged() { canvas.requestPaint() }
        }
    }

    // ---------------------------------------------------------------- 机器人编号徽标
    Item {
        anchors.fill: bg
        z: 5

        Repeater {
            model: root.robotMarkers

            Item {
                required property var modelData
                readonly property int num: Number(modelData.n || 0)
                visible: num > 0
                x: modelData.x * parent.width - width / 2
                y: (1.0 - modelData.y) * parent.height - height / 2

                width: badgeCircle.width
                height: badgeCircle.height

                // 朝向箭头：沿朝向偏移，绕自身中心旋转
                Text {
                    id: headingArrow
                    readonly property real rad: Number(modelData.angle || 0) * Math.PI / 180.0
                    text: "\u25B2"
                    color: modelData.self ? "#8affb0" : (modelData.ally ? "#ff8a8a" : "#8ac8ff")
                    font.pixelSize: 10
                    font.bold: true
                    z: -1
                    x: parent.width / 2 - width / 2 + Math.sin(headingArrow.rad) * 11
                    y: parent.height / 2 - height / 2 - Math.cos(headingArrow.rad) * 11
                    rotation: Number(modelData.angle || 0)
                }

                Rectangle {
                    id: badgeCircle
                    width: 16
                    height: 16
                    radius: 8
                    color: modelData.self ? "#2ecc71" : (modelData.ally ? root.allyColor : root.enemyColor)
                    border.width: modelData.self ? 2 : 1
                    border.color: modelData.self ? "#EAFFF2" : "#D9FFFFFF"

                    Text {
                        anchors.centerIn: parent
                        text: parent.parent.num
                        color: "#ffffff"
                        font.pixelSize: 10
                        font.bold: true
                        style: Text.Outline
                        styleColor: "#99000000"
                    }
                }
            }
        }
    }
}
