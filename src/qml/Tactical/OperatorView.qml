import QtQuick 2.15
import "components"
import ".."

// 操作手视角（仿官方选手端）：
// 背景整屏图传 + 顶部双方机器人条 + 左下自家血量 + 右下小地图 + 中央准星。
Item {
    id: root

    property var gameData: null
    property var dataSource: ({})
    property bool allyIsBlue: false
    property var mapModel: ({})

    readonly property var controlPoints: (root.mapModel && root.mapModel.controlPoints)
        ? root.mapModel.controlPoints : []
    readonly property int degreeRed: root.mapModel ? Number(root.mapModel.controlDegreeRed || 0) : 0
    readonly property int degreeBlue: root.mapModel ? Number(root.mapModel.controlDegreeBlue || 0) : 0
    property var events: []
    // 资源数据（当前经济 / 累计经济 / 科技等级 / 加密等级）
    readonly property var topStatus: (root.dataSource && root.dataSource.topStatusData)
        ? root.dataSource.topStatusData : ({})
    property bool sentryCtrlOpen: false   // 哨兵控制面板展开状态

    // 重点提示：优先用外部传入的决策，其次取 dataSource.mainDecision
    property var decisionIn: ({})
    readonly property var decision: (root.decisionIn && root.decisionIn.title)
        ? root.decisionIn
        : ((root.dataSource && root.dataSource.mainDecision) ? root.dataSource.mainDecision : ({}))
    readonly property string decisionTitle: String(root.decision.title || "")
    readonly property string decisionPriority: String(root.decision.priority || "")
    readonly property string decisionWindow: String(root.decision.windowText || "")
    readonly property string decisionReason: {
        var rs = root.decision.reasons
        return (rs && rs.length > 0) ? String(rs[0]) : ""
    }
    // ---------------- 击杀播报（MOBA 风格） ----------------
    property var prevHp: ({})
    property var killFeed: []          // [{text, color}]
    property string bigKillText: ""
    property color bigKillColor: "#ffd166"
    // MOBA 式击杀横幅：左击杀者头像 / 中“击败” / 右阵亡者头像（带斜杠）
    property string bannerKillerIcon: ""
    property string bannerVictimIcon: ""
    property color bannerKillerColor: "#FF4D4F"
    property color bannerVictimColor: "#4D8CFF"
    property string bannerTitle: "击败"
    property int bannerKillerNumber: 0
    // 金币变化提示
    property string goldToastText: ""
    property int lastAllyEconomy: -1
    property int lastEnemyEconomy: -1
    property int bannerVictimNumber: 0

    // 头像：qrc:/images/my_robot/{red,blue}_{hero,infantry,engineer}.png，哨兵用 robots 里的图

    // 敌方编号去掉 100 前缀：107 → 7
    function displayNumber(n) {
        var v = Number(n || 0)
        return v > 100 ? (v % 100) : v
    }

    function avatarFor(teamEnemy, robotName, robotNumber) {
        var n = String(robotName || "")
        var team = teamEnemy ? "blue" : "red"
        var kind = "hero"
        if (n.indexOf("哨兵") >= 0) kind = "sentry"
        else if (n.indexOf("步兵") >= 0) kind = "infantry"
        else if (n.indexOf("工程") >= 0) kind = "engineer"
        else if (n.indexOf("空中") >= 0 || n.indexOf("无人") >= 0) kind = "airplane"
        else if (n.indexOf("重装") >= 0) kind = "hero"

        if (kind === "sentry")
            return "qrc:/images/robots/" + team + "_sentry.png"
        if (kind === "airplane")
            return "qrc:/images/my_robot/" + team + "_airplane_statusbar_avatar.png"
        return "qrc:/images/my_robot/" + team + "_" + kind + ".png"
    }
    property int enemyKills: 0
    property int streakCount: 0
    property real streakStartMs: 0

    // 复活提示：只往列表里塞一条淡色信息，不弹中央横幅
    function pushInfo(text, color) {
        var list = root.killFeed.slice(0)
        list.unshift({ killer: text, killerColor: color, victim: "", victimColor: color,
                       ts: Date.now(), info: true })
        if (list.length > 4)
            list = list.slice(0, 4)
        root.killFeed = list
    }

    // 击杀播报：左侧击杀者、右侧被杀者，不再另加“击毁/损失”标签
    function pushKill(killerText, killerColor, victimText, victimColor,
                      killerIcon, victimIcon, killerColorHex, victimColorHex, title,
                      killerNumber, victimNumber) {
        var list = root.killFeed.slice(0)
        list.unshift({
            killer: killerText,
            killerColor: killerColor,
            victim: victimText,
            victimColor: victimColor,
            ts: Date.now()
        })
        if (list.length > 4)
            list = list.slice(0, 4)
        root.killFeed = list
        root.bigKillText = victimText
        root.bigKillColor = killerColor
        root.bannerKillerIcon = killerIcon || ""
        root.bannerVictimIcon = victimIcon || ""
        root.bannerKillerColor = killerColorHex || "#FF4D4F"
        root.bannerVictimColor = victimColorHex || "#4D8CFF"
        root.bannerTitle = title || "击败"
        root.bannerKillerNumber = Number(killerNumber || 0)
        root.bannerVictimNumber = Number(victimNumber || 0)
        bigKillTimer.restart()
    }


    // 击杀者推断：协议不提供击杀者，取离被击杀者最近的存活对手编号
    function nearestKillerNumber(enemyIsKiller) {
        var killers = enemyIsKiller ? (root.enemyRobots || []) : (root.allyRobots || [])
        var victims = enemyIsKiller ? (root.allyRobots || []) : (root.enemyRobots || [])
        if (killers.length === 0)
            return 0
        var vx = 0.5, vy = 0.5
        for (var i = 0; i < victims.length; ++i) {
            if (Number(victims[i].currentHP || 0) <= 0) {
                vx = Number(victims[i].x || 0.5)
                vy = Number(victims[i].y || 0.5)
                break
            }
        }
        var best = killers[0], bestD = 1e9
        for (var k = 0; k < killers.length; ++k) {
            var rk = killers[k]
            if (Number(rk.currentHP || 0) <= 0)
                continue
            var dx = Number(rk.x || 0.5) - vx
            var dy = Number(rk.y || 0.5) - vy
            var d = dx * dx + dy * dy
            if (d < bestD) { bestD = d; best = rk }
        }
        return Number(best.number || 0)
    }


    function killerName(enemyIsKiller) {
        var killers = enemyIsKiller ? (root.enemyRobots || []) : (root.allyRobots || [])
        var victims = enemyIsKiller ? (root.allyRobots || []) : (root.enemyRobots || [])
        if (killers.length === 0)
            return ""
        var vx = 0.5, vy = 0.5
        for (var i = 0; i < victims.length; ++i) {
            if (Number(victims[i].currentHP || 0) <= 0) {
                vx = Number(victims[i].x || 0.5)
                vy = Number(victims[i].y || 0.5)
                break
            }
        }
        var best = killers[0], bestD = 1e9
        for (var k = 0; k < killers.length; ++k) {
            var rk = killers[k]
            if (Number(rk.currentHP || 0) <= 0)
                continue
            var dx = Number(rk.x || 0.5) - vx
            var dy = Number(rk.y || 0.5) - vy
            var d = dx * dx + dy * dy
            if (d < bestD) { bestD = d; best = rk }
        }
        return String(best.name || "")
    }

    // 金币增加 → 飘字提示（我方绿、敌方橙）
    function checkEconomy() {
        if (!gameData)
            return
        var mine = Number(gameData.currentTeamEconomy || 0)
        var enemy = root.allyIsBlue ? Number(gameData.redEconomy || 0)
                                    : Number(gameData.blueEconomy || 0)
        if (root.lastAllyEconomy >= 0 && mine > root.lastAllyEconomy) {
            root.goldToastText = "金币 +" + (mine - root.lastAllyEconomy)
            goldToastTimer.restart()
        } else if (root.lastAllyEconomy >= 0 && enemy > root.lastEnemyEconomy) {
            root.goldToastText = "敌方金币 +" + (enemy - root.lastEnemyEconomy)
            goldToastTimer.restart()
        }
        root.lastAllyEconomy = mine
        root.lastEnemyEconomy = enemy
    }

    // 空中系统（6 号）没有血量，永远不会被击毁，不参与击杀判定
    function isAerialSlot(n) {
        return (Number(n || 0) % 100) === 6
    }

    function checkKills() {
        var groups = [
            { list: root.allyRobots || [], enemy: false },
            { list: root.enemyRobots || [], enemy: true }
        ]
        var deadEnemies = 0
        var totalEnemies = 0
        for (var g = 0; g < groups.length; ++g) {
            var arr = groups[g].list
            for (var i = 0; i < arr.length; ++i) {
                var r = arr[i]
                var key = (groups[g].enemy ? "E" : "A") + String(r.number)
                var hp = Number(r.currentHP || 0)
                var prev = root.prevHp[key]
                if (root.isAerialSlot(r.number))
                    continue   // 空中系统跳过

                if (groups[g].enemy) {
                    totalEnemies++
                    if (hp <= 0) deadEnemies++
                }
                if (prev !== undefined && prev > 0 && hp <= 0) {
                    var name = (r.name ? String(r.name) : "机器人")
                    var num = String(r.number)
                    if (groups[g].enemy) {
                        root.enemyKills += 1
                        var kNum = root.nearestKillerNumber(false)
                        var kName = root.killerName(false)
                        root.pushKill("红 " + kNum + " 号", root.allyAccent,
                                      "蓝 " + root.displayNumber(num) + " 号" + name, root.enemyAccent,
                                      root.avatarFor(false, kName, kNum),
                                      root.avatarFor(true, name, num),
                                      "#FF4D4F", "#4D8CFF", "击败", kNum, root.displayNumber(num))
                        var nowMs = Date.now()
                        if (nowMs - root.streakStartMs > 10000) {
                            root.streakStartMs = nowMs
                            root.streakCount = 0
                        }
                        root.streakStartMs = (root.streakCount === 0) ? nowMs : root.streakStartMs
                        root.streakCount += 1
                        if (root.streakCount === 1 && root.enemyKills === 1)
                            root.bigKillText = "首杀！"
                        else if (root.streakCount === 2)
                            root.bigKillText = "双杀！"
                        else if (root.streakCount === 3)
                            root.bigKillText = "三杀！"
                        else if (root.streakCount >= 4)
                            root.bigKillText = "大杀特杀！"
                        else
                            root.bigKillText = "蓝 " + root.displayNumber(num) + " 号" + name
                        bigKillTimer.restart()
                    } else {
                        var kNum2 = root.nearestKillerNumber(true)
                        var kName2 = root.killerName(true)
                        root.pushKill("蓝 " + root.displayNumber(kNum2) + " 号", root.enemyAccent,
                                      "红 " + num + " 号" + name, root.allyAccent,
                                      root.avatarFor(true, kName2, kNum2),
                                      root.avatarFor(false, name, num),
                                      "#4D8CFF", "#FF4D4F", "被击败", root.displayNumber(kNum2), num)
                    }
                }
                // 复活检测：上一帧已阵亡，现在血量回来了
                if (prev !== undefined && prev <= 0 && hp > 0) {
                    var rsName = (r.name ? String(r.name) : "机器人")
                    var rsNum = root.displayNumber(r.number)
                    var teamTag = groups[g].enemy ? "蓝 " : "红 "
                    root.pushInfo(teamTag + rsNum + " 号" + rsName + " 已复活", "#7ED957")
                }
                root.prevHp[key] = hp
            }
        }
        if (totalEnemies > 0 && deadEnemies === totalEnemies && root.bigKillText !== "团灭！")
            root.pushKill("红方", root.allyAccent, "团灭", "#ffd166",
                          "", "", "#FFD166", "#FFD166", "团灭", 0, 0)
    }

    readonly property color decisionColor: root.decisionPriority === "P0" ? "#ff4d4f"
        : (root.decisionPriority === "P1" ? "#ffb020" : "#4fd8ff")


    // 建筑血量比例（0~1）
    readonly property real baseRatio: root.gameData
        ? Number(root.allyIsBlue ? root.gameData.blueBaseHealth : root.gameData.redBaseHealth)
          / Math.max(1, Number(root.allyIsBlue ? root.gameData.blueBaseMaxHealth : root.gameData.redBaseMaxHealth))
        : 0
    readonly property real outpostRatio: root.gameData
        ? Number(root.allyIsBlue ? root.gameData.blueOutpostHealth : root.gameData.redOutpostHealth)
          / Math.max(1, Number(root.allyIsBlue ? root.gameData.blueOutpostMaxHealth : root.gameData.redOutpostMaxHealth))
        : 0
    readonly property real enemyBaseRatio: root.gameData
        ? Number(root.allyIsBlue ? root.gameData.redBaseHealth : root.gameData.blueBaseHealth)
          / Math.max(1, Number(root.allyIsBlue ? root.gameData.redBaseMaxHealth : root.gameData.blueBaseMaxHealth))
        : 0
    readonly property real enemyOutpostRatio: root.gameData
        ? Number(root.allyIsBlue ? root.gameData.redOutpostHealth : root.gameData.blueOutpostHealth)
          / Math.max(1, Number(root.allyIsBlue ? root.gameData.redOutpostMaxHealth : root.gameData.blueOutpostMaxHealth))
        : 0

    readonly property color allyAccent: allyIsBlue ? "#38bdf8" : "#ff4d4f"
    readonly property color enemyAccent: allyIsBlue ? "#ff4d4f" : "#38bdf8"

    readonly property var allyRobots: gameData
        ? (allyIsBlue ? gameData.blueTeamData : gameData.redTeamData) : []

    // 小地图数据：雷达没数据时用机器人实时坐标兜底，保证能看到编号点位
    readonly property var minimapModel: {
        var m = root.mapModel || ({})
        var allies = m.allyRobots || []
        var enemies = m.enemyRobots || []
        if (allies.length > 0 || enemies.length > 0)
            return m

        var outAllies = []
        var mine = root.allyRobots || []
        for (var i = 0; i < mine.length; ++i) {
            var a = mine[i]
            outAllies.push({ id: Number(a.robotId !== undefined ? a.robotId : (a.number || 0)), x: Number(a.x || 0) / 28.0, y: Number(a.y || 0) / 15.0, angle: Number(a.angle !== undefined ? a.angle : (a.yaw || 0)) })
        }
        var outEnemies = []
        var foes = root.enemyRobots || []
        for (var j = 0; j < foes.length; ++j) {
            var e = foes[j]
            outEnemies.push({ id: Number(e.robotId !== undefined ? e.robotId : (e.number || 0)), x: Number(e.x || 0) / 28.0, y: Number(e.y || 0) / 15.0, angle: Number(e.angle !== undefined ? e.angle : (e.yaw || 0)) })
        }
        return { allyRobots: outAllies, enemyRobots: outEnemies,
                 controlPoints: m.controlPoints || [], controlZones: m.controlZones || [] }
    }
    readonly property var enemyRobots: gameData
        ? (allyIsBlue ? gameData.redTeamData : gameData.blueTeamData) : []

    readonly property var selfRobot: {
        if (!gameData || !allyRobots)
            return null
        var id = Number(gameData.currentRobotId || 1)
        for (var i = 0; i < allyRobots.length; ++i) {
            if (Number(allyRobots[i].number) === id)
                return allyRobots[i]
        }
        return allyRobots.length > 0 ? allyRobots[0] : null
    }

    readonly property bool hasVideo: gameData
        && gameData.hasHeroFrame && gameData.heroFrameSource.length > 0

    readonly property int gameTime: gameData ? Number(gameData.remainingTime || 0) : 0
    readonly property string timeText: {
        var t = Math.max(0, root.gameTime)
        var m = Math.floor(t / 60), s = t % 60
        return m + ":" + (s < 10 ? "0" + s : s)
    }

    Timer {
        interval: 1000
        running: true
        repeat: true
        onTriggered: root.checkKills()
    }

    Timer {
        id: bigKillTimer
        interval: 2500
        onTriggered: root.bigKillText = ""
    }

    Timer {
        interval: 1000
        running: true
        repeat: true
        onTriggered: {
            var now = Date.now()
            var out = []
            for (var i = 0; i < root.killFeed.length; ++i) {
                if (now - root.killFeed[i].ts < 8000)
                    out.push(root.killFeed[i])
            }
            if (out.length !== root.killFeed.length)
                root.killFeed = out
        }
    }

    // ---------------------------------------------------------------- 背景图传
    Rectangle {
        anchors.fill: parent
        color: "#05080d"
    }

    Image {
        anchors.fill: parent
        visible: root.hasVideo
        source: root.hasVideo ? root.gameData.heroFrameSource : ""
        fillMode: Image.PreserveAspectCrop
        cache: false
        smooth: true
    }

    Text {
        anchors.centerIn: parent
        visible: !root.hasVideo
        text: "等待机器人图传…"
        color: "#3d4c5f"
        font.pixelSize: 20
        font.bold: true
    }

    // 上下压暗，保证 HUD 可读
    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: "#cc04070c" }
            GradientStop { position: 0.18; color: "#00000000" }
            GradientStop { position: 0.82; color: "#00000000" }
            GradientStop { position: 1.0; color: "#e604070c" }
        }
    }


    // ---------------------------------------------------------------- 左侧竖排标签
    Column {
        anchors.left: parent.left
        anchors.leftMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        spacing: 10

        Repeater {
            model: ["系统", "机器人"]

            Rectangle {
                width: 26
                height: 64
                radius: 4
                color: Qt.rgba(0.05, 0.08, 0.12, 0.7)
                border.color: "#2b3d52"

                Text {
                    anchors.centerIn: parent
                    text: String(modelData)
                    color: "#9fb2c6"
                    font.pixelSize: 11
                    rotation: -90
                }
            }
        }
    }


    // ---------------------------------------------------------------- 中央准星
    Item {
        anchors.centerIn: parent
        width: 120
        height: 120

        Rectangle {
            anchors.centerIn: parent
            width: 34; height: 1
            color: Qt.rgba(1, 1, 1, 0.75)
        }
        Rectangle {
            anchors.centerIn: parent
            width: 1; height: 34
            color: Qt.rgba(1, 1, 1, 0.75)
        }
        Rectangle {
            anchors.centerIn: parent
            width: 58; height: 58
            radius: 29
            color: "transparent"
            border.color: Qt.rgba(1, 1, 1, 0.35)
            border.width: 1
        }
    }

    // ---------------------------------------------------------------- 左下：自家状态（仿选手端）
    Item {
        id: selfPanel

        anchors.left: parent.left
        anchors.leftMargin: 18
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 78
        width: 460
        height: 150

        readonly property var buffs: root.gameData ? (root.gameData.buffTimedData || ({})) : ({})
        readonly property int atkLevel: Number((buffs.attack || {}).level || 0)
        readonly property int defLevel: Number((buffs.defense || {}).level || 0)
        readonly property int vulLevel: Number((buffs.vulnerability || {}).level || 0)
        readonly property int coolLevel: Number((buffs.cooling || {}).level || 0)
        readonly property bool outOfCombat: root.gameData ? Boolean(root.gameData.isOutOfCombat) : true
        readonly property real hpRatio: root.selfRobot && Number(root.selfRobot.maxHP) > 0
            ? Math.max(0, Math.min(1, Number(root.selfRobot.currentHP) / Number(root.selfRobot.maxHP)))
            : 0
        // 弹夹允许发弹量（0x0208 允许发弹量）
        readonly property int ammo17: root.selfRobot ? Number(root.selfRobot.allowedAmmo17mm || 0) : 0
        readonly property int ammo42: root.selfRobot ? Number(root.selfRobot.allowedAmmo42mm || 0) : 0
        readonly property bool hasAmmo42: ammo42 > 0
    // 0x0202 热量 / 0x0201 缓冲能量与功率
    readonly property int heatNow: root.selfRobot ? Number(root.selfRobot.currentHeat || 0) : 0
    readonly property int heatCap: Math.max(1, root.selfRobot ? Number(root.selfRobot.heatLimit || 260) : 260)
    readonly property int energyNow: root.selfRobot ? Number(root.selfRobot.bufferEnergy || 0) : 0
    readonly property int powerNow: root.selfRobot ? Number(root.selfRobot.power || 0) : 0

        // 头像 + 等级
        Item {
            id: avatarBox
            width: 92; height: 92
            anchors.left: parent.left
            anchors.bottom: parent.bottom

            Image {
                anchors.fill: parent
                source: root.selfRobot ? String(root.selfRobot.icon || "") : ""
                fillMode: Image.PreserveAspectFit
                visible: source != ""
            }

            Rectangle {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                width: 22; height: 22
                radius: 11
                color: "#0d3248"
                border.color: "#4fd8ff"
                Text {
                    anchors.centerIn: parent
                    text: root.selfRobot ? String(root.selfRobot.level || 1) : "1"
                    color: "#ffffff"
                    font.pixelSize: 12
                    font.bold: true
                }
            }
        }

        // buff 图标
        Row {
            anchors.left: avatarBox.right
            anchors.leftMargin: 10
            anchors.top: parent.top
            spacing: 8

            Repeater {
                model: [
                    { shown: selfPanel.defLevel !== 0, txt: (selfPanel.defLevel > 0 ? "防御 " : "易伤 ")
                                                          + Math.abs(selfPanel.defLevel) + "%",
                      col: selfPanel.defLevel > 0 ? "#5ad67d" : "#ff6b6b" },
                    { shown: selfPanel.atkLevel !== 0, txt: "攻击 " + selfPanel.atkLevel + "%",
                      col: "#ffb020" },
                    { shown: selfPanel.coolLevel !== 0, txt: "冷却 " + selfPanel.coolLevel + "%",
                      col: "#38bdf8" }
                ]

                Rectangle {
                    visible: Boolean(modelData.shown)
                    width: visible ? 74 : 0
                    height: 20
                    radius: 10
                    color: Qt.rgba(0.05, 0.08, 0.12, 0.8)
                    border.color: String(modelData.col)
                    border.width: 1

                    Text {
                        anchors.centerIn: parent
                        text: String(modelData.txt)
                        color: String(modelData.col)
                        font.pixelSize: 10
                        font.bold: true
                    }
                }
            }
        }

        // 血量条 + 数值
        Item {
            anchors.left: avatarBox.right
            anchors.leftMargin: 10
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 62

            Rectangle {
                id: hpBar
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 18
                height: 26
                radius: 3
                color: "#12161c"
                border.color: "#2b3d52"

                Rectangle {
                    height: parent.height - 2
                    anchors.left: parent.left
                    anchors.leftMargin: 1
                    anchors.verticalCenter: parent.verticalCenter
                    width: (parent.width - 2) * selfPanel.hpRatio
                    color: selfPanel.hpRatio <= 0.25 ? "#ff4d4f" : "#e03b3b"
                    radius: 2
                }

                Text {
                    anchors.centerIn: parent
                    text: root.selfRobot
                          ? (String(root.selfRobot.currentHP) + " / " + String(root.selfRobot.maxHP))
                          : "-- / --"
                    color: "#ffffff"
                    font.pixelSize: 18
                    font.bold: true
                    style: Text.Outline
                    styleColor: "#000000"
                }

                // 脱战状态
                Text {
                    anchors.right: parent.right
                    anchors.rightMargin: -78
                    anchors.verticalCenter: parent.verticalCenter
                    text: selfPanel.outOfCombat ? "已脱战" : "交战中"
                    color: selfPanel.outOfCombat ? "#5ad67d" : "#ff6b6b"
                    font.pixelSize: 12
                    font.bold: true
                }
            }

            // 缓冲能量条（0x0201，上限 60 J）
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 8
                height: 4
                radius: 2
                color: "#12161c"

                Rectangle {
                    height: parent.height
                    radius: 2
                    width: parent.width * Math.max(0, Math.min(1, selfPanel.energyNow / 60))
                    color: "#5fd3a0"
                }
            }

            // 热量条
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 6
                radius: 3
                color: "#12161c"

                Rectangle {
                    height: parent.height
                    radius: 3
                    width: parent.width * Math.max(0, Math.min(1,
                        selfPanel.heatNow / selfPanel.heatCap))
                    color: "#4fd8ff"
                }

                Text {
                    anchors.right: parent.right
                    anchors.rightMargin: 2
                    anchors.verticalCenter: parent.verticalCenter
                    text: "热量 " + selfPanel.heatNow + "/" + selfPanel.heatCap
                    color: "#9fb2c6"
                    font.pixelSize: 9
                    style: Text.Outline
                    styleColor: "#000000"
                }
            }
        }

        // 允许发弹量（电量条下方）
        Text {
            id: ammoAllowText
            anchors.left: avatarBox.right
            anchors.leftMargin: 10
            anchors.bottom: parent.bottom
            anchors.bottomMargin: -20
            text: "允许发弹量  " + selfPanel.ammo17
                  + (selfPanel.hasAmmo42 ? ("  |  42mm " + selfPanel.ammo42) : "")
            color: (selfPanel.ammo17 + selfPanel.ammo42) > 0 ? "#FFD166" : "#8FA9BD"
            font.pixelSize: 13
            font.bold: true
            style: Text.Outline
            styleColor: "#000000"
        }
    }

    // ---------------------------------------------------------------- 右侧：击杀播报列表
    Column {
        anchors.right: parent.right
        anchors.rightMargin: 18
        anchors.top: parent.top
        anchors.topMargin: 190      // 放到顶部标头下方，避免被阵容条遮挡
        spacing: 4
        z: 55

        Repeater {
            model: root.killFeed

            Rectangle {
                width: 300
                height: 28
                radius: 3
                color: Qt.rgba(0.05, 0.08, 0.12, 0.78)
                border.color: String(modelData.killerColor)
                border.width: 1

                // 复活提示（单行文字）
                Text {
                    anchors.centerIn: parent
                    visible: !!modelData.info
                    text: String(modelData.killer)
                    color: String(modelData.killerColor)
                    font.pixelSize: 12
                }

                Row {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8
                    visible: !modelData.info

                    // 左：击杀者
                    Item {
                        width: parent.width * 0.46
                        height: parent.height

                        Text {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            text: String(modelData.killer)
                            color: String(modelData.killerColor)
                            font.pixelSize: 13
                            font.bold: true
                        }
                    }

                    // 中：击杀符号
                    Item {
                        width: parent.width * 0.08
                        height: parent.height

                        Text {
                            anchors.centerIn: parent
                            text: "⚔"
                            color: "#8FA3B8"
                            font.pixelSize: 12
                        }
                    }

                    // 右：被杀者
                    Item {
                        width: parent.width * 0.46
                        height: parent.height

                        Text {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            text: String(modelData.victim)
                            color: String(modelData.victimColor)
                            font.pixelSize: 13
                            font.bold: true
                        }
                    }
                }
            }
        }
    }

    // ---------------------------------------------------------------- 中央：MOBA 式击杀横幅
    Item {
        id: bigKillBanner
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: -260
        width: 420
        height: 96
        visible: bigKillTimer.running

        Row {
            anchors.centerIn: parent
            spacing: 18

            // 左：击杀者头像
            Item {
                width: 76
                height: 76

                Image {
                    anchors.fill: parent
                    fillMode: Image.PreserveAspectCrop
                    source: root.bannerKillerIcon
                }

                Rectangle {
                    anchors.fill: parent
                    radius: width / 2
                    color: "transparent"
                    border.width: 3
                    border.color: root.bannerKillerColor
                }

                // 击杀者号码
                Rectangle {
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.rightMargin: -2
                    anchors.bottomMargin: -2
                    width: 24
                    height: 24
                    radius: 12
                    color: root.bannerKillerColor
                    border.width: 2
                    border.color: "#0B1220"
                    visible: root.bannerKillerNumber > 0

                    Text {
                        anchors.centerIn: parent
                        text: root.bannerKillerNumber
                        color: "#FFFFFF"
                        font.pixelSize: 12
                        font.bold: true
                    }
                }
            }

            // 中：击败
            Column {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2

                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: root.bannerTitle
                    color: "#FFD166"
                    font.pixelSize: 26
                    font.bold: true
                    style: Text.Outline
                    styleColor: "#000000"
                }

                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: root.bigKillText
                    color: "#E8EFF6"
                    font.pixelSize: 12
                    style: Text.Outline
                    styleColor: "#000000"
                }
            }

            // 右：阵亡者头像（带红色斜杠）
            Item {
                width: 76
                height: 76

                Image {
                    anchors.fill: parent
                    fillMode: Image.PreserveAspectCrop
                    source: root.bannerVictimIcon
                    opacity: 0.55
                }

                Rectangle {
                    anchors.fill: parent
                    radius: width / 2
                    color: "transparent"
                    border.width: 3
                    border.color: root.bannerVictimColor
                    opacity: 0.6
                }

                // 阵亡者号码
                Rectangle {
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.rightMargin: -2
                    anchors.bottomMargin: -2
                    width: 24
                    height: 24
                    radius: 12
                    color: root.bannerVictimColor
                    border.width: 2
                    border.color: "#0B1220"
                    visible: root.bannerVictimNumber > 0

                    Text {
                        anchors.centerIn: parent
                        text: root.bannerVictimNumber
                        color: "#FFFFFF"
                        font.pixelSize: 12
                        font.bold: true
                    }
                }

                // 斜杠
                Item {
                    anchors.fill: parent
                    rotation: -45

                    Rectangle {
                        anchors.centerIn: parent
                        width: parent.width * 1.05
                        height: 8
                        radius: 4
                        color: "#E03B3B"
                    }
                }
            }
        }

        SequentialAnimation on scale {
            running: bigKillBanner.visible
            NumberAnimation { from: 1.25; to: 1.0; duration: 220; easing.type: Easing.OutBack }
        }
    }

    // ---------------------------------------------------------------- 官方风格状态条（金币 / 重建次数 / 护盾）
    Rectangle {
        id: officialBar
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: 196      // 上移，避开中央“击败”击杀横幅
        width: 420
        height: 30
        radius: 6
        color: Qt.rgba(0.04, 0.06, 0.09, 0.82)
        border.width: 1
        border.color: Qt.rgba(0.4, 0.5, 0.62, 0.35)

        Row {
            anchors.centerIn: parent
            spacing: 18

            // 金币
            Row {
                spacing: 6
                anchors.verticalCenter: parent.verticalCenter

                Rectangle {
                    width: 16; height: 16; radius: 8
                    color: "#FFD166"
                    Text {
                        anchors.centerIn: parent
                        text: "$"
                        color: "#3A2A00"
                        font.pixelSize: 10
                        font.bold: true
                    }
                }

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: gameData ? String(gameData.currentTeamEconomy || 0) : "0"
                    color: "#FFD166"
                    font.pixelSize: 14
                    font.bold: true
                }
            }

            // 分隔
            Rectangle { width: 1; height: 16; color: Qt.rgba(1,1,1,0.15)
                        anchors.verticalCenter: parent.verticalCenter }

            // 前哨剩余重建次数
            Row {
                spacing: 6
                anchors.verticalCenter: parent.verticalCenter

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "剩余重建"
                    color: "#8FA3B8"
                    font.pixelSize: 11
                }

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: gameData
                          ? String((root.allyIsBlue ? gameData.blueOutpostRebuildCount
                                                    : gameData.redOutpostRebuildCount) || 0)
                          : "0"
                    color: "#E8EFF6"
                    font.pixelSize: 14
                    font.bold: true
                }
            }

            Rectangle { width: 1; height: 16; color: Qt.rgba(1,1,1,0.15)
                        anchors.verticalCenter: parent.verticalCenter }

            // 护盾状态
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: {
                    if (!gameData)
                        return "护盾 --"
                    var red = Boolean(gameData.redBaseInvincible)
                    var blue = Boolean(gameData.blueBaseInvincible)
                    var mine = root.allyIsBlue ? blue : red
                    var theirs = root.allyIsBlue ? red : blue
                    if (mine) return "己方护盾激活"
                    if (theirs) return "敌方护盾激活"
                    return "双方无护盾"
                }
                color: text.indexOf("己方") >= 0 ? "#66CCFF"
                     : (text.indexOf("敌方") >= 0 ? "#FF9A9A" : "#8FA3B8")
                font.pixelSize: 12
                font.bold: true
            }
        }
    }

    // ---------------------------------------------------------------- 占点进度提示
    CaptureProgressBar {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: 320
        width: Math.min(parent.width * 0.6, 560)
        z: 30
    }

    // ---------------------------------------------------------------- 金币飘字
    Timer {
        id: goldToastTimer
        interval: 2200
        onTriggered: root.goldToastText = ""
    }

    Timer {
        interval: 500
        running: true
        repeat: true
        onTriggered: root.checkEconomy()
    }

    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 180
        visible: root.goldToastText.length > 0
        text: root.goldToastText
        color: "#FFD166"
        font.pixelSize: 22
        font.bold: true
        style: Text.Outline
        styleColor: "#000000"

        SequentialAnimation on opacity {
            running: parent.visible
            NumberAnimation { from: 0.0; to: 1.0; duration: 180 }
        }
    }

    // ---------------------------------------------------------------- 右下：小地图
    Rectangle {
        anchors.right: parent.right
        anchors.rightMargin: 18
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 54
        width: 340
        height: 196
        radius: 6
        color: Qt.rgba(0.03, 0.05, 0.08, 0.8)
        border.color: "#2b3d52"
        border.width: 1
        clip: true

        OperatorMiniMap {
            anchors.fill: parent
            anchors.margins: 4
            model: root.minimapModel
            allyIsBlue: root.allyIsBlue
            selfRobotId: root.gameData ? Number(root.gameData.currentRobotId || 0) : 0
        }
    }

    // ---------------------------------------------------------------- 底部中央：重点提示
    Rectangle {
        id: keyHint
        visible: root.decisionTitle.length > 0
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 152
        width: Math.min(560, Math.max(320, hintText.implicitWidth + 40))
        height: 44
        radius: 5
        color: Qt.rgba(0.05, 0.08, 0.12, 0.82)
        border.color: root.decisionColor
        border.width: 2

        Column {
            anchors.centerIn: parent
            spacing: 1

            Text {
                id: hintText
                anchors.horizontalCenter: parent.horizontalCenter
                text: "重点：" + root.decisionTitle
                      + (root.decisionPriority.length > 0 ? "   " + root.decisionPriority : "")
                      + (root.decisionWindow.length > 0 ? "   " + root.decisionWindow : "")
                color: root.decisionColor
                font.pixelSize: 16
                font.bold: true
                style: Text.Outline
                styleColor: "#000000"
            }

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: root.decisionReason.length > 0
                text: root.decisionReason
                color: "#cfd8e3"
                font.pixelSize: 10
            }
        }
    }

    // ---------------------------------------------------------------- 底部中央：兑换面板提示
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 96
        width: 260
        height: 40
        radius: 4
        color: Qt.rgba(0.05, 0.08, 0.12, 0.72)
        border.color: "#2b3d52"

        Column {
            anchors.centerIn: parent
            spacing: 2
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "H"
                color: "#ffffff"
                font.pixelSize: 13
                font.bold: true
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "按 H 打开远程兑换面板"
                color: "#9fb2c6"
                font.pixelSize: 9
            }
        }
    }

    // ---------------------------------------------------------------- 底部状态灯（两行，仿选手端）
    Column {
        anchors.left: parent.left
        anchors.leftMargin: 18
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 6
        spacing: 2

        Row {
            spacing: 14
            Repeater {
                model: ["机器人", "遥控器", "自定义控制器", "图传", "RFID识别"]
                Row {
                    spacing: 4
                    Rectangle {
                        width: 6; height: 6; radius: 3
                        anchors.verticalCenter: parent.verticalCenter
                        color: index === 0 ? (root.selfRobot ? "#5ad67d" : "#ff6b6b")
                             : (index === 3 ? (root.hasVideo ? "#5ad67d" : "#ff6b6b")
                                            : "#6b7a8a")
                    }
                    Text {
                        text: String(modelData)
                        color: "#9fb2c6"
                        font.pixelSize: 10
                    }
                }
            }
        }

        Row {
            spacing: 14
            Repeater {
                model: ["模块", "UWB", "底盘", "云台", "17mm电源", "42mm电源"]
                Row {
                    spacing: 4
                    Rectangle {
                        width: 6; height: 6; radius: 3
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#6b7a8a"
                    }
                    Text {
                        text: String(modelData)
                        color: "#9fb2c6"
                        font.pixelSize: 10
                    }
                }
            }
        }
    }

    // ---------------------------------------------------------------- 顶部标头（与指挥屏一致：前哨站/基地血量）
    TopInfoBar {
        id: operatorHeader
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 176          // 与指挥屏一致，完整显示阵容条与建筑血量
        z: 40
    }


    // ---------------------------------------------------------------- 哨兵控制（2027 协议 2.2.31）
    Rectangle {
        id: sentryCtrlBtn
        // 仅半自动哨兵需要指挥手干预
        visible: root.gameData
                 && root.gameData.sentryModeChosen
                 && Number(root.gameData.sentryMode) === 1
        width: 92
        height: 28
        anchors.right: parent.right
        anchors.rightMargin: 18
        anchors.top: parent.top
        anchors.topMargin: 44
        radius: 5
        color: sentryBtnMouse.containsMouse ? "#164f6d" : Qt.rgba(0.05, 0.10, 0.16, 0.85)
        border.color: root.sentryCtrlOpen ? "#ffd166" : "#4fd8ff"
        border.width: 1
        z: 60

        Text {
            anchors.centerIn: parent
            text: root.sentryCtrlOpen ? "收起哨兵" : "哨兵控制"
            color: root.sentryCtrlOpen ? "#ffd166" : "#effbff"
            font.pixelSize: 11
            font.bold: true
        }

        onVisibleChanged: if (!visible) root.sentryCtrlOpen = false

        MouseArea {
            id: sentryBtnMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: root.sentryCtrlOpen = !root.sentryCtrlOpen
        }
    }

    Rectangle {
        id: sentryCtrlPanel
        visible: root.sentryCtrlOpen && sentryCtrlBtn.visible
        width: 260
        height: 132
        anchors.right: parent.right
        anchors.rightMargin: 18
        anchors.top: sentryCtrlBtn.bottom
        anchors.topMargin: 6
        radius: 4
        color: Qt.rgba(0.04, 0.06, 0.09, 0.92)
        border.width: 1
        border.color: "#2E4A66"
        z: 60

        readonly property var commands: [
            { id: 1,  label: "补血点补弹" },
            { id: 3,  label: "远程补弹" },
            { id: 4,  label: "远程回血" },
            { id: 5,  label: "确认复活" },
            { id: 6,  label: "金币复活" },
            { id: 7,  label: "进攻姿态" },
            { id: 8,  label: "防御姿态" },
            { id: 9,  label: "移动姿态" },
            { id: 10, label: "强化进攻" },
            { id: 11, label: "强化防御" },
            { id: 12, label: "强化移动" }
        ]

        Grid {
            anchors.fill: parent
            anchors.margins: 6
            columns: 2
            spacing: 4

            Repeater {
                model: sentryCtrlPanel.commands

                Rectangle {
                    required property var modelData
                    width: 122
                    height: 22
                    radius: 3
                    color: cmdMouse.containsMouse ? "#16324A" : "#0E1A26"
                    border.width: 1
                    border.color: "#22405C"

                    Text {
                        anchors.centerIn: parent
                        text: modelData.label
                        color: "#C6D6E6"
                        font.pixelSize: 10
                    }

                    MouseArea {
                        id: cmdMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            if (typeof network !== "undefined" && network
                                    && network.sendSentryCtrlCommand)
                                network.sendSentryCtrlCommand(modelData.id)
                            root.sentryCtrlOpen = false
                        }
                    }
                }
            }
        }
    }


    // ---------------------------------------------------------------- 左上角：资源面板
    Row {
        id: opResourceRow
        // 与顶部“我方机器人”阵容条左对齐（TopInfoBar 内阵容起始约 210 设计像素）
        anchors.left: parent.left
        anchors.leftMargin: Math.round(210 * (root.width / 1672))
        anchors.top: parent.top
        anchors.topMargin: 182
        spacing: 6
        z: 30

        readonly property var cards: ([
            { title: "当前经济", value: Number(root.topStatus.allyRemainingEconomy || 0) },
            { title: "累计经济", value: Number(root.topStatus.allyTotalEconomyObtained || 0) },
            { title: "科技等级", value: Number(root.topStatus.allyTechLevel || 0) },
            { title: "加密等级", value: Number(root.topStatus.allyEncryptionLevel || 0) }
        ])

        Repeater {
            model: opResourceRow.cards

            Rectangle {
                required property var modelData
                width: 96
                height: 46
                radius: 4
                color: Qt.rgba(0.04, 0.07, 0.11, 0.86)
                border.width: 1
                border.color: "#2E4A66"

                Text {
                    anchors.top: parent.top
                    anchors.topMargin: 6
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: modelData.title
                    color: "#8FB2C9"
                    font.pixelSize: 10
                }

                Text {
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 6
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: modelData.value
                    color: "#FFD166"
                    font.pixelSize: 15
                    font.bold: true
                }
            }
        }
    }

}
