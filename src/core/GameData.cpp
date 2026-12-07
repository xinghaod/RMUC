// SPDX-License-Identifier: MIT
/**
 * @file GameData.cpp
 * @brief 比赛数据中心实现
 * @details 实现了比赛数据的初始化、更新、查询和统计功能。
 * @author Clear
 * @date 2025-11-29
 * @copyright Copyright (c) 2025 Fudan University EGA Team (复旦大学星云 EGA 机器人战队).
 */

#include "GameData.h"
#include "ControlPointModel.h"
#include "robomaster.pb.h"
#include "GameConstants.h"
#include "FieldLayout2027.h"
#include <QColor>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVariantMap>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include "PopupStateMachine.h"

static QString getRobotName(int robotId);
static QString getRobotColor(int robotId);

namespace {
// ===== 演示模式 =====
// 无外部位置源时给机器人一个椭圆巡游轨迹，让地图上能看到会动的标记。
// 坐标单位与 GameData 一致（米），地图 28m x 15m。
struct DemoHome {
  qreal cx;  // 椭圆中心 X
  qreal cy;  // 椭圆中心 Y
  qreal rx;  // X 半径
  qreal ry;  // Y 半径
  qreal speed; // 角速度（弧度/秒）
  qreal phase; // 初相位
};

DemoHome demoHomeForId(quint8 id) {
  const int slot = (id > 100) ? (id - 100) : id;
  const bool isBlue = id > 100;
  // 红方在地图下半区，蓝方在上半区；ID 决定横向站位，避免标记重叠。
  const qreal cx = isBlue ? 21.0 : 7.0;
  const qreal baseY = 2.5 + (slot - 1) * 2.2;
  switch (slot) {
  case 1:  return {cx, baseY, 2.2, 1.1, 0.22, 0.0};       // 重装
  case 3:  return {cx, baseY, 2.6, 1.4, 0.28, 1.1};       // 步兵3
  case 4:  return {cx, baseY, 2.6, 1.4, 0.25, 2.3};       // 步兵4
  case 6:  return {cx, baseY, 2.0, 1.8, 0.34, 3.1};       // 空中系统
  case 7:  return {cx, baseY, 0.9, 0.9, 0.18, 4.0};       // 哨兵（小范围）
  default: return {cx, baseY, 1.5, 1.0, 0.20, 0.0};
  }
}

float sanitizeFiniteRuneAverage(float value) {
  if (std::isfinite(static_cast<double>(value))) {
    return value;
  }
  return 0.0f;
}

RobotType robotTypeFromProtocolId(quint32 robotId, quint32 fallbackType) {
  const quint32 normalizedId = robotId % 100;
  switch (normalizedId) {
  case 1:
    return RobotType::HERO;
  case 2:
    return RobotType::ENGINEER;
  case 3:
    return RobotType::INFANTRY_3;
  case 4:
    return RobotType::INFANTRY_4;
  case 5:
    return RobotType::INFANTRY_5;
  case 6:
    return RobotType::AERIAL;
  case 7:
    return RobotType::SENTRY;
  default:
    break;
  }

  switch (fallbackType) {
  case 1:
    return RobotType::HERO;
  case 2:
    return RobotType::ENGINEER;
  case 3:
    return RobotType::INFANTRY_3;
  case 4:
    return RobotType::INFANTRY_4;
  case 5:
    return RobotType::INFANTRY_5;
  case 6:
    return RobotType::AERIAL;
  case 7:
    return RobotType::SENTRY;
  case 8:
    return RobotType::DART;
  case 9:
    return RobotType::RADAR;
  default:
    return RobotType::INFANTRY_3;
  }
}

QList<int> radarRobotOrderForPerspective(bool isBluePerspective) {
  // RM2027：ID2/102 为保留位，无机器人，不参与雷达列表。
  const QList<int> redOrder{1, 3, 4, 6, 7};
  const QList<int> blueOrder{101, 103, 104, 106, 107};
  return isBluePerspective ? (redOrder + blueOrder) : (blueOrder + redOrder);
}

QString dartTargetName(int targetId) {
  switch (targetId) {
  case 1:
    return QStringLiteral("前哨站");
  case 2:
    return QStringLiteral("基地固定目标");
  case 3:
    return QStringLiteral("基地随机固定目标");
  case 4:
    return QStringLiteral("基地随机移动目标");
  case 5:
    return QStringLiteral("基地末端移动目标");
  default:
    return QStringLiteral("未知目标");
  }
}

QString assemblyResultText(int resultCode) {
  switch (resultCode) {
  case 0:
    return QStringLiteral("装配成功");
  case 1:
    return QStringLiteral("能量单元拔出，装配失败");
  case 2:
    return QStringLiteral("装配超时，装配失败");
  case 3:
    return QStringLiteral("离开装配区过久，装配失败");
  case 4:
    return QStringLiteral("机器人战亡，装配失败");
  case 5:
    return QStringLiteral("四级难度未满足完成协作时限，装配失败");
  case 6:
    return QStringLiteral("主动退出装配，装配失败");
  case 7:
    return QStringLiteral("装配完成但未检测到能量单元");
  case 8:
    return QStringLiteral("缓冲期到期，装配流程强制结束");
  default:
    return QStringLiteral("装配结果未知");
  }
}


QString normalizedSystemMessageColor(const QString &color) {
  static const QString kDefaultColor = QStringLiteral("#E5E5E5");
  if (color.isEmpty()) {
    return kDefaultColor;
  }

  const QColor parsedColor(color);
  return parsedColor.isValid() ? color : kDefaultColor;
}
float robotShootSpeedLimit(RobotType type) {
  switch (type) {
  case RobotType::HERO:
    return static_cast<float>(RM::RobotStats::HERO_BULLET_SPEED_LIMIT);
  case RobotType::INFANTRY_3:
  case RobotType::INFANTRY_4:
  case RobotType::INFANTRY_5:
  case RobotType::AERIAL:
  case RobotType::SENTRY:
    return static_cast<float>(RM::RobotStats::ROBOT_BULLET_SPEED_LIMIT);
  case RobotType::ENGINEER:
  case RobotType::DART:
  case RobotType::RADAR:
  default:
    return 0.0f;
  }
}

quint16 robotTabShootSpeedLimit(RobotType type) {
  return static_cast<quint16>(robotShootSpeedLimit(type));
}

QString robotTabAvatarSource(const RobotData &robot) {
  const QString teamPrefix =
      robot.team == TeamColor::BLUE ? QStringLiteral("blue")
                                    : QStringLiteral("red");

  switch (robot.type) {
  case RobotType::HERO:
    return QStringLiteral("qrc:/images/top_robots/%1_teammate_avatar_hero.png")
        .arg(teamPrefix);
  case RobotType::ENGINEER:
    return QStringLiteral(
               "qrc:/images/top_robots/%1_teammate_avatar_engineer.png")
        .arg(teamPrefix);
  case RobotType::INFANTRY_3:
  case RobotType::INFANTRY_4:
  case RobotType::INFANTRY_5:
    return QStringLiteral(
               "qrc:/images/top_robots/%1_teammate_avatar_soldier.png")
        .arg(teamPrefix);
  case RobotType::AERIAL:
    return QStringLiteral(
               "qrc:/images/top_robots/%1_teammate_avatar_airplane.png")
        .arg(teamPrefix);
  case RobotType::SENTRY:
    return QStringLiteral("qrc:/images/top_robots/%1_guard_avatar.png")
        .arg(teamPrefix);
  default:
    return QStringLiteral("qrc:/images/robot_avatar.png");
  }
}

quint16 robotTabDefaultMaxHp(RobotType type) {
  switch (type) {
  case RobotType::HERO:
    return 400;   // 2027 表 5-16
  case RobotType::ENGINEER:
    return 250;
  case RobotType::INFANTRY_3:
  case RobotType::INFANTRY_4:
  case RobotType::INFANTRY_5:
    return 200;
  case RobotType::AERIAL:
    return 250;
  case RobotType::SENTRY:
    return 400;   // 2027 自动哨兵
  default:
    return 0;
  }
}

bool robotConnectedForTab(const RobotData &robot) {
  const bool hasStaticConnection = robot.tabStaticConnected;
  const bool hasGlobalHealth =
      robot.hasTabGlobalSnapshot && robot.tabGlobalCurrentHP > 0;
  return hasStaticConnection || hasGlobalHealth;
}

quint16 robotDisplayHpForPanels(const RobotData &robot) {
  if (robot.hasTabGlobalSnapshot && robot.tabGlobalCurrentHP > 0) {
    return robot.tabGlobalCurrentHP;
  }
  return robotConnectedForTab(robot) ? robot.currentHP : 0;
}

quint16 robotDisplayMaxHpForPanels(const RobotData &robot) {
  if (!robotConnectedForTab(robot)) {
    return 0;
  }
  return robot.maxHP > 0 ? robot.maxHP : robotTabDefaultMaxHp(robot.type);
}

quint8 robotDisplayLevelForPanels(const RobotData &robot) {
  return robotConnectedForTab(robot)
             ? static_cast<quint8>(std::max(1, static_cast<int>(robot.level)))
             : 0;
}

//根据bufftype获取buff指针
const RobotData::BuffTimedData *timedBuffByType(const RobotData *robot, quint8 buffType) {
  return robot ? robot->buffs.byType(buffType) : nullptr;
}

RobotData::BuffTimedData *timedBuffByType(RobotData *robot, quint8 buffType) {
  return robot ? robot->buffs.byType(buffType) : nullptr;
}

//打包buff信息
QVariantMap toBuffTimedVariant(quint8 buffType,
                               const RobotData::BuffTimedData *state) {
  QVariantMap map;
  map["type"] = static_cast<int>(buffType);
  map["level"] = state ? static_cast<int>(state->level) : 0;
  map["maxTime"] = state ? static_cast<int>(state->maxTime) : 0;
  map["leftTime"] = state ? static_cast<int>(state->leftTimeAtSync) : 0;
  return map;
}

QVariantMap toBuffTimedVariant(quint8 buffType, int level, int maxTime, int leftTime) {
  QVariantMap map;
  map["type"] = static_cast<int>(buffType);
  map["level"] = level;
  map["maxTime"] = qMax(0, maxTime);
  map["leftTime"] = qMax(0, leftTime);
  return map;
}

//机器人基础id
constexpr quint8 kRadarRobotBaseIds[] = {1, 2, 3, 4, 6, 7};

//根据红蓝方和机器人基础id获取机器人id
quint8 teamRobotId(quint8 baseId, TeamColor team) {
  return (team == TeamColor::RED) ? baseId : static_cast<quint8>(baseId + 100);
}

//当前是否是正式比赛阶段
bool isBattleStage(GameStage stage) {
  return stage != GameStage::NOT_STARTED &&
         stage != GameStage::PREPARATION &&
         stage != GameStage::SELF_CHECK &&
         stage != GameStage::COUNTDOWN &&
         stage != GameStage::SETTLEMENT;
}

QString officialEventPopupMessageForEvent(const robomaster::Event &data,
                                          const RobotData *currentRobot,
                                          int currentRuneType) {
  const int eventId = data.event_id();
  const QString param = QString::fromStdString(data.param()).trimmed();
  const TeamColor currentTeam = currentRobot ? currentRobot->team : TeamColor::RED;

  auto teamText = [](TeamColor team) {
    return team == TeamColor::RED ? QStringLiteral("红") : QStringLiteral("蓝");
  };

  switch (eventId) {
  case 1: {
    const QStringList parts = param.split(",");
    if (parts.size() == 2) {
      bool okVictim = false;
      bool okKiller = false;
      const quint8 victimId = static_cast<quint8>(parts[0].toUInt(&okVictim));
      const quint8 killerId = static_cast<quint8>(parts[1].toUInt(&okKiller));
      if (okVictim && okKiller) {
        if (killerId % 100 == 10 || killerId == victimId) {
          const TeamColor victimTeam = victimId >= 100 ? TeamColor::BLUE : TeamColor::RED;
          return QStringLiteral("%1方%2机器人阵亡")
              .arg(teamText(victimTeam), getRobotName(victimId));
        }

        const TeamColor killerTeam = killerId >= 100 ? TeamColor::BLUE : TeamColor::RED;
        const TeamColor victimTeam = victimId >= 100 ? TeamColor::BLUE : TeamColor::RED;
        return QStringLiteral("%1方%2机器人击毁了%3方%4机器人")
            .arg(teamText(killerTeam), getRobotName(killerId),
                 teamText(victimTeam), getRobotName(victimId));
      }
    }
    return QStringLiteral("机器人击毁事件");
  }
  case 2: {
    bool ok = false;
    const uint targetId = param.toUInt(&ok);
    if (ok) {
      if (targetId == 11) {
        return QStringLiteral("红方前哨站被摧毁");
      }
      if (targetId == 111) {
        return QStringLiteral("蓝方前哨站被摧毁");
      }
    }
    return QStringLiteral("前哨站被摧毁");
  }
  case 3: {
    const QStringList parts = param.split(",");
    if (parts.size() >= 2) {
      bool okArms = false;
      const int activatedArms = parts[0].trimmed().toInt(&okArms);
      bool okAvg = false;
      const float averageRings = parts[1].trimmed().toFloat(&okAvg);
      if (okArms && okAvg) {
        QString msg =
            QStringLiteral("能量机关状态更新：已激活%1个灯臂，平均环数%2")
                .arg(activatedArms)
                .arg(QString::number(averageRings, 'f', 1));
        // 附加各组环数/增量对
        QStringList groupParts;
        for (int i = 2; i + 1 < parts.size(); i += 2) {
          bool okGAvg = false;
          const float gAvg = parts[i].trimmed().toFloat(&okGAvg);
          bool okDelta = false;
          const int gDelta = parts[i + 1].trimmed().toInt(&okDelta);
          if (okGAvg) {
            groupParts.append(QStringLiteral("%1/Δ%2").arg(
                QString::number(gAvg, 'f', 1)).arg(gDelta));
          }
        }
        if (!groupParts.isEmpty()) {
          msg += QStringLiteral("，各组 ") + groupParts.join(QStringLiteral(", "));
        }
        return msg;
      }
    }
    if (!parts.isEmpty()) {
      bool ok = false;
      const int activatedArms = parts[0].trimmed().toInt(&ok);
      if (ok) {
        return QStringLiteral("能量机关状态更新：已激活%1个灯臂").arg(activatedArms);
      }
    }
    return QStringLiteral("能量机关状态更新");
  }
  case 4: {
    bool ok = false;
    const int protocolRuneType = param.toInt(&ok);
    const int resolvedRuneType = ok ? ((protocolRuneType == 2) ? 1 : 0) : currentRuneType;
    return QStringLiteral("%1方激活了%2能量机关")
        .arg(teamText(currentTeam), resolvedRuneType == 0 ? QStringLiteral("小")
                                                         : QStringLiteral("大"));
  }
  case 5:
    return QStringLiteral("己方重装累计造成伤害 %1").arg(param);
  case 6:
    return QStringLiteral("对方重装累计造成伤害 %1").arg(param);
  case 7: {
    if (param.compare("RED", Qt::CaseInsensitive) == 0) {
      return QStringLiteral("红方呼叫了空中支援");
    }
    if (param.compare("BLUE", Qt::CaseInsensitive) == 0) {
      return QStringLiteral("蓝方呼叫了空中支援");
    }
    if (param.isEmpty()) {
      return QStringLiteral("对方呼叫了空中支援");
    }
    return QStringLiteral("空中支援事件");
  }
  case 8:
    return QString();
  case 9: {
    QString normalizedParam = param;
    normalizedParam.replace(QStringLiteral("，"), QStringLiteral(","));
    const QStringList parts = normalizedParam.split(",");
    bool okTeam = false;
    bool okTarget = false;
    const int hitTeam = parts.value(0).trimmed().toInt(&okTeam);
    const int targetId = parts.value(1).trimmed().toInt(&okTarget);
    if (okTeam && okTarget) {
      return QStringLiteral("%1方飞镖命中%2")
          .arg(hitTeam == 1 ? QStringLiteral("红") : QStringLiteral("蓝"),
               dartTargetName(targetId));
    }
    return QStringLiteral("飞镖命中事件");
  }
  case 10:
    return QStringLiteral("对方飞镖闸门开启");
  case 11:
    return QStringLiteral("基地遭受攻击");
  case 12:
    return QStringLiteral("对方前哨站停转");
  case 13:
    return QStringLiteral("对方基地护甲展开");
  case 14:
    return QStringLiteral("对方请求四级装配，进入强制退出缓冲期");
  case 15: {
    bool ok = false;
    const int result = param.toInt(&ok);
    if (ok) {
      return QStringLiteral("装配结果：%1").arg(assemblyResultText(result));
    }
    return QStringLiteral("装配流程状态更新");
  }
  case 100:
    return param.isEmpty() ? QStringLiteral("自定义事件通知") : param;
  case 2000:
    return QStringLiteral("比赛结果已更新");
  case 3001:
    return QStringLiteral("全员踢出状态已开启");
  case 3002:
    return QStringLiteral("全员踢出状态已解除");
  default:
    return QString();
  }
}

} // namespace



/**
 * @brief 构造函数
 * @details 初始化比赛数据，包括机器人、基地、增益点等，并启动定时器。
 *
 * @param parent 父对象
 */
GameData::GameData(QObject *parent)
    : QObject(parent), m_currentRobotId(1), m_gameTimer(new QTimer(this)) {
  initializeRobots();

  // 演示模式：默认开启，可用 RM_DEMO_ROBOTS=0 关闭。
  // 没有外部位置源时，机器人按椭圆轨迹缓慢移动；收到真实位置包会自动关闭。
  const QString demoEnv = qEnvironmentVariable("RM_DEMO_ROBOTS").trimmed();
  m_demoMode = !(demoEnv == "0" || demoEnv.compare("false", Qt::CaseInsensitive) == 0);
  if (m_demoMode) {
    applyDemoRobotSnapshot();
    m_demoClock.start();
  }

  // 初始化基地数据（RM2027：基地 10000，前哨站 1000）
  m_redBase.team = TeamColor::RED;
  m_redBase.currentHP = RM::Base::MAX_HP;
  m_redBase.maxHP = RM::Base::MAX_HP;

  m_blueBase.team = TeamColor::BLUE;
  m_blueBase.currentHP = RM::Base::MAX_HP;
  m_blueBase.maxHP = RM::Base::MAX_HP;

  m_totalKills = 0;

  // 初始化前哨站数据
  m_redOutpostData.team = TeamColor::RED;
  m_redOutpostData.currentHP = RM::Outpost::MAX_HP;
  m_redOutpostData.maxHP = RM::Outpost::MAX_HP;
  m_redOutpostData.isDestroyed = false;

  m_blueOutpostData.team = TeamColor::BLUE;
  m_blueOutpostData.currentHP = RM::Outpost::MAX_HP;
  m_blueOutpostData.maxHP = RM::Outpost::MAX_HP;
  m_blueOutpostData.isDestroyed = false;

  // 初始化比赛状态
  m_gameState.gameTime = 420; // 7分钟
  m_gameState.currentRound = 1;
  m_gameState.gameProgress = GameStage::NOT_STARTED;
  m_gameState.gameStarted = false;
  m_gameState.gameEnded = false;

  // 初始化增益点
  m_buffPoints.clear();
  for (int i = 0; i < 3; ++i) { // 通常有3个增益点
    BuffPointData buffPoint;
    buffPoint.pointId = i + 1;
    buffPoint.energyValue = 0;
    buffPoint.maxEnergyValue = 1000;
    buffPoint.isActivated = false;
    buffPoint.controllingTeam = TeamColor::RED;
    m_buffPoints.append(buffPoint);
  }

  // 初始化哨兵状态（RM2027 表 5.7.2：自动哨兵 400）
  m_redSentry.isAlive = true;
  m_redSentry.currentHP = 400;
  m_redSentry.maxHP = 400;
  m_redSentry.isInvincible = false;

  m_blueSentry.isAlive = true;
  m_blueSentry.currentHP = 400;
  m_blueSentry.maxHP = 400;
  m_blueSentry.isInvincible = false;

  // 设置定时器
  connect(m_gameTimer, &QTimer::timeout, this, &GameData::onUpdateTimer);
  m_gameTimer->start(100); // 100ms更新一次

  // 连接信号以触发无参数的 QML 代理信号
  connect(this, &GameData::baseHealthUpdated, this,
          [this](TeamColor) { emit baseHealthUpdatedProxy(); });
  connect(this, &GameData::outpostHealthUpdated, this,
          [this](TeamColor) { emit outpostHealthUpdatedProxy(); });
  connect(this, &GameData::outpostRebuildCountChanged, this,
          [this]() { emit outpostRebuildCountProxy(); });
  connect(this, &GameData::gameStateUpdated, this, [this]() {
    emit baseHealthUpdatedProxy();
  }); // GameState更新也可能影响基地无敌状态

  // 初始化弹窗状态机，用于集中管理弹窗展现逻辑
  m_popupStateMachine = new PopupStateMachine(this);
  connect(m_popupStateMachine, &PopupStateMachine::activePopupsChanged, this,
          &GameData::onPopupStateMachineUpdated);
  connect(m_popupStateMachine, &PopupStateMachine::popupPayloadChanged, this,
          &GameData::onPopupPayloadFromStateMachine);

  // 初始化 UI 刷新定时器，用于驱动脱战倒计时等随时间变化的状态
  m_uiRefreshTimer = new QTimer(this);
  connect(m_uiRefreshTimer, &QTimer::timeout, this, [this]() {
    // 检查当前机器人是否处于非脱战状态，如果是，则每秒通知 UI 重新读取倒计时
    const RobotData *robot = getCurrentRobot();
    emit myRobotUpdated();

  });
  m_uiRefreshTimer->start(1000); // 1秒一次
}

QImage GameData::heroFrame() const {
  QMutexLocker locker(&m_mutex);
  return m_heroFrame;
}

bool GameData::hasHeroFrame() const {
  QMutexLocker locker(&m_mutex);
  return !m_heroFrame.isNull();
}

void GameData::onVideoFrameReceived(const QImage &frame) {
  {
    QMutexLocker locker(&m_mutex);
    m_heroFrame = frame;
    ++m_heroFrameRevision;
    m_heroFrameDataUrl.clear();
  }
  emit heroFrameUpdated();
}

void GameData::clearHeroFrame() {
  {
    QMutexLocker locker(&m_mutex);
    m_heroFrame = QImage();
    ++m_heroFrameRevision;
    m_heroFrameDataUrl.clear();
  }
  qDebug() << "[herovideo] GameData: Cleared hero frame";
  emit heroFrameUpdated();
}

quint64 GameData::heroFrameRevision() const {
  QMutexLocker locker(&m_mutex);
  return m_heroFrameRevision;
}

QString GameData::heroFrameSource() const {
  QMutexLocker locker(&m_mutex);
  if (m_heroFrame.isNull()) {
    return QString();
  }
  return QStringLiteral("image://herovideo/frame?rev=%1").arg(m_heroFrameRevision);
}

QString GameData::heroFrameDataUrl() const {
  QMutexLocker locker(&m_mutex);
  return m_heroFrameDataUrl;
}

/**
 * @brief 初始化机器人数据
 * @details 创建红蓝双方共14个机器人的初始数据，设定ID、类型、血量上限等。
 */
void GameData::initializeRobots() {
  m_robots.clear();

  // 红方机器人（RM2027：ID2 为保留位、ID5 未使用，均不创建）
  for (int i = 1; i <= 7; ++i) {
    if (i == 2 || i == 5) {
      continue;
    }
    RobotData robot;
    robot.robotId = i;
    robot.team = TeamColor::RED;

    switch (i) {
    case 1:
      robot.type = RobotType::HERO;
      robot.maxHP = 200;
      robot.heroRigMode = 0;
      break;
    case 3:
      robot.type = RobotType::INFANTRY_3;
      robot.maxHP = 200;
      robot.infantry17mmMode = 0;
      break;
    case 4:
      robot.type = RobotType::INFANTRY_4;
      robot.maxHP = 200;
      robot.infantry17mmMode = 0;
      break;
    case 6:
      robot.type = RobotType::AERIAL;
      robot.maxHP = 250;
      break;
    case 7:
      robot.type = RobotType::SENTRY;
      robot.maxHP = 200;
      break;
    }

    // 未收到真实静态状态前，默认按"未知且离线"处理，避免顶部列表预亮。
    robot.maxHP = 0;
    robot.currentHP = 0;
    robot.status = RobotStatus::OFFLINE;
    robot.level = 1;
    robot.experience = 0;
    robot.maxExperience = 100;
    robot.maxPower = 0;
    robot.power = 0;
    robot.heatLimit = 0;
    robot.currentHeat = 0;
    robot.isClientConnected = false;
    robot.isControllerConnected = false;
    robot.allowedAmmo17mm = 0;
    robot.allowedAmmo42mm = 0;
    robot.fortressBonusAmmo = 0;
    robot.shootSpeedLimit = 0.0f;
    robot.tabShootSpeedLimit = 0;
    robot.lastUpdateTime = QDateTime::currentDateTime();
    robot.q2HeatThreshold = robot.heatLimit + 100;

    m_robots.append(robot);
  }

  // 蓝方机器人（RM2027：ID102 为保留位、ID105 未使用，均不创建）
  for (int i = 101; i <= 107; ++i) {
    if (i == 102 || i == 105) {
      continue;
    }
    RobotData robot;
    robot.robotId = i;
    robot.team = TeamColor::BLUE;

    switch (i) {
    case 101:
      robot.type = RobotType::HERO;
      robot.maxHP = 200;
      robot.heroRigMode = 0;
      break;
    case 103:
      robot.type = RobotType::INFANTRY_3;
      robot.maxHP = 200;
      robot.infantry17mmMode = 0;
      break;
    case 104:
      robot.type = RobotType::INFANTRY_4;
      robot.maxHP = 200;
      robot.infantry17mmMode = 0;
      break;
    case 105:
      robot.type = RobotType::INFANTRY_5;
      robot.maxHP = 200;
      robot.infantry17mmMode = 0;
      break;
    case 106:
      robot.type = RobotType::AERIAL;
      robot.maxHP = 250;
      break;
    case 107:
      robot.type = RobotType::SENTRY;
      robot.maxHP = 600;
      break;
    }

    // 未收到真实静态状态前，默认按"未知且离线"处理，避免顶部列表预亮。
    robot.maxHP = 0;
    robot.currentHP = 0;
    robot.status = RobotStatus::OFFLINE;
    robot.level = 1;
    robot.experience = 0;
    robot.maxExperience = 100;
    robot.maxPower = 0;
    robot.power = 0;
    robot.heatLimit = 0;
    robot.currentHeat = 0;
    robot.isClientConnected = false;
    robot.isControllerConnected = false;
    robot.allowedAmmo17mm = 0;
    robot.allowedAmmo42mm = 0;
    robot.fortressBonusAmmo = 0;
    robot.shootSpeedLimit = 0.0f;
    robot.tabShootSpeedLimit = 0;
    robot.lastUpdateTime = QDateTime::currentDateTime();
    robot.q2HeatThreshold = robot.heatLimit + 100;

    m_robots.append(robot);
  }
}

/**
 * @brief 根据机器人ID获取其机器人类型
 * @param robotId 机器人ID (1-7: 红方, 101-107: 蓝方)
 * @return RobotType 对应的机器人类型
 */
RobotType GameData::getRobotTypeById(quint8 robotId) {
  // 按照 RoboMaster 规则：蓝方 ID = 红方 ID + 100
  // 取模 100 可以统一红蓝两方的基础 ID (1-7/9)
  int baseId = robotId % 100;
  switch(baseId){
    case 1:
      return RobotType::HERO;
    case 2:
      return RobotType::ENGINEER;
    case 3:
      return RobotType::INFANTRY_3;
    case 4:
      return RobotType::INFANTRY_4;
    case 6:
      return RobotType::AERIAL;
    case 7:
      return RobotType::SENTRY;
  }
  return RobotType::INFANTRY_3;
}

/**
 * @brief 根据ID获取机器人数据
 * @param robotId 机器人ID
 * @return const RobotData* 机器人数据指针，如果未找到则返回 nullptr
 */
const RobotData *GameData::getRobotById(quint8 robotId) const {
  for (const auto &robot : m_robots) {
    if (robot.robotId == robotId) {
      return &robot;
    }
  }
  return nullptr;
}

GameData::~GameData() {
  // 析构函数实现
}

//封装了 HP/Level 等全量状态更新，以及 击杀、复活、伤害检测 逻辑
void GameData::emitDataChanged() {
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  if (now - m_lastDataChangedMs < kDataChangedMinIntervalMs) {
    return; // 节流：不到 50ms 跳过本次发射
  }
  m_lastDataChangedMs = now;
  emit dataChanged();
}

void GameData::updateStandardStatus(RobotData *robot, const robomaster::RobotStatus &data) {
    if (!robot) return;

    // 保存旧状态用于比较(击杀逻辑)
    bool wasAlive = (robot->status != RobotStatus::DESTROYED) && (robot->currentHP > 0);
    quint16 prevHP = robot->currentHP;
    // 更新机器人id
    robot->robotId = data.id();
    robot->isClientConnected = true;
    robot->isControllerConnected = true;

    robot->type = static_cast<RobotType>(data.type());
    robot->shootSpeedLimit = robotShootSpeedLimit(robot->type);
    robot->tabShootSpeedLimit = robotTabShootSpeedLimit(robot->type);
    robot->level = data.level();
    robot->currentHP = data.hp();
    robot->maxHP = data.max_hp();
    robot->currentRoundMaxHP =
        qMax(robot->currentRoundMaxHP, qMax(robot->currentHP, robot->maxHP));
    if (data.heat() > 0) {
        robot->currentHeat = static_cast<quint16>(data.heat());
    }

    //热量上限
    if (data.heat_limit() > 0)
        robot->heatLimit = data.heat_limit();
    //热量冷却值/s
    if (data.cooling_value() > 0)
        robot->coolingValue = static_cast<quint16>(data.cooling_value());
    //底盘功率上限
    if (data.power_limit() > 0) {
        robot->maxPower = data.power_limit();
        robot->maxChassisEnergy = robot->maxPower; // 同步给UI
    }

    // 更新底盘使能状态 (用于推断超速/超功率惩罚)
    robot->chassisEnabled = data.chassis_enabled();
    // 更新枪口使能状态 (0=锁定, 1=使能)
    robot->shooterLocked = !data.shooter_enabled();

    if (data.buff_mask() > 0)
        robot->buffMask = data.buff_mask();

    robot->lastUpdateTime = QDateTime::currentDateTime();

    // 全量状态更新后，立即检查热量超限状态
    checkHeatLimit(robot);

    // 收到标准状态包说明该机器人已在协议侧出现；从 OFFLINE/DESTROYED 恢复到在线状态。
    robot->status = robot->currentHP > 0 ? RobotStatus::NORMAL
                                         : RobotStatus::DESTROYED;

    // 伤害检测：如果血量减少且非死亡重置
    if (robot->currentHP < prevHP && prevHP > 0) {
        robot->isOutOfCombat = false;
        robot->lastDamageTime = QDateTime::currentDateTime();
    }

    // 复活检测：若之前HP为0且当前HP>0，视为"复活"，重置 ~ 面板伤害统计
    if (prevHP == 0 && robot->currentHP > 0) {
        resetInjuryStatsOnRespawn();
    }
}

//封装了射速上限计算和超速判定逻辑
void GameData::checkSpeedLimit(RobotData *robot, bool isPenaltyTriggered) {
    if (!robot) return;

    // --- 射速上限计算 ---
    // 计算当前模式下的射速上限
    float limit = 30.0f; // 默认上限(如步兵)

    if (robot->type == RobotType::INFANTRY_3 ||
        robot->type == RobotType::INFANTRY_4 ||
        robot->type == RobotType::INFANTRY_5 ||
        robot->type == RobotType::AERIAL ||
        robot->type == RobotType::SENTRY) {
        limit = 25.0f;
    } else if (robot->type == RobotType::HERO) {
        // 重装机器人 42mm 特殊逻辑（2027）：
        // 默认 12m/s
        // 远程优先 (heroRigMode==0) + 部署模式 (chassisEnabled==false) -> 16.5m/s
        bool isRangePriority = (robot->heroRigMode == 0);
        bool isDeploymentMode = !robot->chassisEnabled; // 底盘断电视为进入部署模式

        if (isRangePriority && isDeploymentMode) {
            limit = 16.5f;
        } else {
            limit = 12.0f;
        }
    }
    robot->shootSpeedLimit = limit;

    if(robot->speedLockState!=SpeedLockState::PermanentLocked){
        // 仅当收到 PenaltyInfo 且射速确实超限时，才判定锁定状态
        // 如果没有 PenaltyInfo，即使超速也不触发锁定逻辑 (等待服务器判罚)
        if (isPenaltyTriggered && robot->muzzleVelocity > limit && robot->currentHP > 0 && robot->status != RobotStatus::DESTROYED) {

            // 根据射击初速度超限惩罚机制计算锁定时间
            float v1 = robot->muzzleVelocity;
            float v0 = limit;
            int lockTime = 0;
            SpeedLockState newState = SpeedLockState::Normal;

            if (robot->type == RobotType::HERO) {
                // 重装机器人 (42mm 弹丸)
                bool isDeployment = (v0 > 13.0f);

                if (isDeployment) {
                    // 部署模式 (Table Col 3)
                    if (v1 <= 18.0f) {
                        lockTime = 15;
                        newState = SpeedLockState::Locked15s;
                    } else {
                        lockTime = 999;
                        newState = SpeedLockState::PermanentLocked;
                    }
                } else {
                    // 非部署模式 (Table Col 2)
                    if (v1 <= 1.1f * v0) {
                        lockTime = 15;
                        newState = SpeedLockState::Locked15s;
                    } else if (v1 <= 1.2f * v0) {
                        lockTime = 20;
                        newState = SpeedLockState::Locked20s;
                    } else {
                        lockTime = 999;
                        newState = SpeedLockState::PermanentLocked;
                    }
                }
            } else {
                // 17mm 弹丸 (步兵、空中、哨兵) (Table Col 1)
                float diff = v1 - v0;
                if (diff < 5.0f) {
                    lockTime = 15;
                    newState = SpeedLockState::Locked15s;
                } else if (diff < 10.0f) {
                    lockTime = 20;
                    newState = SpeedLockState::Locked20s;
                } else {
                    lockTime = 999;
                    newState = SpeedLockState::PermanentLocked;
                }
            }

            robot->speedLockSeconds = lockTime;
            robot->speedLockState = newState;
        } else {
            robot->speedLockState=SpeedLockState::Normal;
            robot->speedLockSeconds = 0;
        }
    }

}

void GameData::checkHeatLimit(RobotData *robot, bool isPenaltyConfirmed) {
    if (!robot) return;

    // 基础参数校验
    if (robot->heatLimit == 0) return; // 尚未获取到上限，不进行判断

    // 计算 Q2 (二级超限阈值/永久封锁阈值)
    // 步兵/空中/哨兵 (17mm): Q2 = Limit + 100
    // 重装 (42mm): Q2 = Limit + 200
    int q2Threshold = robot->heatLimit + 100;
    if (robot->type == RobotType::HERO) {
        q2Threshold = robot->heatLimit + 200;
    }

    if(!robot->shooterPermanentLocked){
        // 判定热量超限状态
        if (robot->currentHeat > robot->heatLimit) {
            robot->isHeatOverLimit = true; // 标记为过热

            // 判断是否达到严重超限(Q2) - 仅作为严重程度标记，不用于推断锁定
            // 引入 PenaltyInfo 判断：只有当收到判罚确认且热量超过 Q2 时，才标记为永久锁定
            if (isPenaltyConfirmed && robot->currentHeat > q2Threshold) {
                robot->shooterPermanentLocked = true;
            }

            // 计算冷却到 Limit 以下所需的时间
            int diff = robot->currentHeat - robot->heatLimit;
            double coolingRate = qMax(1.0, static_cast<double>(robot->coolingValue));

            double secs = std::ceil(static_cast<double>(diff) / coolingRate);
            robot->heatLockSeconds = static_cast<quint16>(secs);

        }else if(robot->isHeatOverLimit  && robot->currentHeat==0){
            robot->isHeatOverLimit = false;
        }else {
            // 热量正常
            robot->isHeatOverLimit = false; // 重置过热标记
            robot->heatLockSeconds = 0;
            // 如果热量恢复正常，重置严重超限标记（具体是否解锁由协议 shooter_enabled 决定）
            robot->shooterPermanentLocked = false;
        }
    }

}


/**
 * @brief 更新比赛时间
 * @details 增加比赛时间计数并发出信号。
 */
void GameData::updateGameTime() {
  // 兼容旧模拟器和测试的自增入口；正式比赛时间仍以服务端状态为准。
  m_gameState.gameTime++;
  emit gameTimeUpdated(m_gameState.gameTime);
  emitDataChanged();
}

QString GameData::outOfCombatStatus()const{
  const RobotData *robot = getCurrentRobot();
  if (!robot) return "";
  if (robot->isOutOfCombat) return "已脱战";
  else{
    int remaining = robot->outOfCombatCountdown;
    if (remaining <= 0) return "已脱战";
    return QString("%1s 后脱战").arg(remaining);
  }
}


QString GameData::chassisStatus() const {
  const RobotData *robot = getCurrentRobot();
  if (!robot) return "";

  if (robot->chassisOverPowerCutSeconds > 0) {
    return QString("超限断电 %1s").arg(robot->chassisOverPowerCutSeconds);
  }

  const auto &chassisPower = robot->buffs.chassisPower;
  if (chassisPower.level > 0 && chassisPower.leftTimeAtSync > 0) {
    return QString("%1s").arg(chassisPower.leftTimeAtSync);
  }

  return "";
}

const RobotData *GameData::getCurrentRobot() const {
  return getRobotById(m_currentRobotId);
}

const QList<RobotData> GameData::getRobotsByTeam(TeamColor team) const {
  QList<RobotData> result;
  for (const auto &robot : m_robots) {
    if (robot.team == team) {
      result.append(robot);
    }
  }
  return result;
}

QString GameData::getFormattedGameTime() const {
  int minutes = m_gameState.gameTime / 60;
  int seconds = m_gameState.gameTime % 60;
  return QString("%1:%2")
      .arg(minutes, 2, 10, QChar('0'))
      .arg(seconds, 2, 10, QChar('0'));
}

QString GameData::getFormattedStageElapsedTime() const {
  int minutes = m_gameState.stageElapsed / 60;
  int seconds = m_gameState.stageElapsed % 60;
  return QString("%1:%2")
      .arg(minutes, 2, 10, QChar('0'))
      .arg(seconds, 2, 10, QChar('0'));
}

QString GameData::gamePhaseString() const {
  switch (m_gameState.gameProgress) {
  case GameStage::NOT_STARTED:
    return "未开始";
  case GameStage::PREPARATION:
    return "准备阶段";
  case GameStage::SELF_CHECK:
    return "自检阶段";
  case GameStage::COUNTDOWN:
    return "倒计时";
  case GameStage::BATTLE:
    return "战斗阶段";
  case GameStage::SETTLEMENT:
    return "结算阶段";
  default:
    return "未知阶段";
  }
}

QVariantList GameData::activePopups() const {
  if (!m_popupStateMachine) return {};
  return m_popupStateMachine->activePopups();
}

QVariantMap GameData::robotRespawnStatus() const {
  return m_lastRespawnStatus;
}

QVariantMap GameData::normalizeRobotRespawnStatus(const QVariantMap &status) const {
  QVariantMap normalized = status;
  auto copyIfMissing = [&](const QString &key) {
    if (!normalized.contains(key) && m_lastRespawnStatus.contains(key)) {
      normalized.insert(key, m_lastRespawnStatus.value(key));
    }
  };

  copyIfMissing(QStringLiteral("is_pending_respawn"));
  copyIfMissing(QStringLiteral("total_respawn_progress"));
  copyIfMissing(QStringLiteral("current_respawn_progress"));
  copyIfMissing(QStringLiteral("robot_index"));
  copyIfMissing(QStringLiteral("robot_id"));

  const bool isPending = normalized.value("is_pending_respawn", false).toBool();
  const bool canFreeRespawn =
      normalized.value("can_free_respawn", false).toBool();
  quint32 total = normalized.value("total_respawn_progress", 0).toUInt();
  quint32 current = normalized.value("current_respawn_progress", 0).toUInt();
  const quint32 lastTotal = m_lastRespawnStatus.value("total_respawn_progress", 0).toUInt();
  const quint32 lastCurrent = m_lastRespawnStatus.value("current_respawn_progress", 0).toUInt();

  if (isPending && m_lastRespawnStatus.value("is_pending_respawn", false).toBool()) {
    if (total == 0 && lastTotal > 0) total = lastTotal;
    if (lastTotal > 0 && total == lastTotal) {
      if (current == 0 && lastCurrent > 0) current = lastCurrent;
      if (current < lastCurrent) current = lastCurrent;
    }
  }

  // 服务端允许免费复活时，以该标志为最终结论。部分完成帧会把 proto3 进度清零，
  // 此处沿用上一帧总进度并投影为完成态，避免界面和快捷键停在最后一步。
  if (isPending && canFreeRespawn && lastTotal > 0) {
    total = lastTotal;
    current = total;
  }

  if (total > 0 && current > total) current = total;
  normalized.insert("total_respawn_progress", total);
  normalized.insert("current_respawn_progress", current);

  return normalized;
}

void GameData::onPopupStateMachineUpdated() {
  // 槽函数：当状态机激活集合变化时通知 QML/外部
  emit activePopupsChanged();
  // 诊断日志：输出数量和类型列表，便于判断状态机是否产出弹窗
  QVariantList list = activePopups();
  QStringList types;
  for (const QVariant &v : list) {
    if (v.canConvert<QVariantMap>()) {
      QVariantMap m = v.toMap();
      types << m.value("type").toString();
    } else {
      types << v.toString();
    }
  }
  qDebug() << "GameData: activePopups changed, count=" << list.size() << "types=" << types;
}

void GameData::onPopupPayloadFromStateMachine(const QString &type, const QVariantMap &payload) {
  // 处理来自状态机的 payload 增量更新，针对不同类型做转发
  // 注意：RobotRespawn 已从状态机解耦，不再经此路径

  // 其他类型：直接转发给 QML/外部，QML 可选择按 type 处理
  emit popupPayloadUpdated(type, payload);
}

//将 C++ 的 RobotData 结构体转换为 QML 可读的 QVariantMap （即 JSON 对象）
QVariantMap GameData::getRobotInfo(int robotId) const {
  const RobotData *robot = getRobotById(robotId);
  QVariantMap map;
  if (robot) {
    const bool panelConnected = robotConnectedForTab(*robot);
    const int panelHp = static_cast<int>(robotDisplayHpForPanels(*robot));
    const int panelMaxHp = static_cast<int>(robotDisplayMaxHpForPanels(*robot));
    const int panelLevel = static_cast<int>(robotDisplayLevelForPanels(*robot));
    // 基础血量
    map["robotId"] = robot->robotId;
    map["hp"] = robot->currentHP;
    map["maxHp"] = robot->maxHP;
    map["isDead"] = (robot->status == RobotStatus::DESTROYED);
    map["isOffline"] = (robot->status == RobotStatus::OFFLINE);
    map["isClientConnected"] = robot->isClientConnected;
    map["isControllerConnected"] = robot->isControllerConnected;
    map["status"] = static_cast<int>(robot->status);
    map["type"] = static_cast<int>(robot->type);
    map["isOutOfCombat"] = robot->isOutOfCombat; // 暴露脱战状态
    map["canRemoteHeal"] = robot->canRemoteHeal;
    map["canRemoteAmmo"] = robot->canRemoteAmmo;
    map["canRemoteExchange"] = robot->canRemoteHeal || robot->canRemoteAmmo;

    // 热量数据 (用于热量环)
    map["currentHeat"] = robot->currentHeat;
    map["heatLimit"] = robot->heatLimit > 0 ? robot->heatLimit : 240; // 默认240
    map["shooterLocked"] = robot->shooterLocked;
    map["shooterPermanentLocked"] = robot->shooterPermanentLocked;
    map["heatLockSeconds"] = robot->heatLockSeconds;
    map["isHeatOverLimit"] = robot->isHeatOverLimit; // 暴露给 QML

    // 弹丸数据 (允许发弹量)
    map["allowedAmmo17mm"] = robot->allowedAmmo17mm;
    map["allowedAmmo42mm"] = robot->allowedAmmo42mm;
    map["fortressBonusAmmo"] = robot->fortressBonusAmmo; // 堡垒储备弹药
    map["speedLockState"] = static_cast<int>(robot->speedLockState); // 射速超限锁定状态
    map["speedLockSeconds"] = robot->speedLockSeconds; // 超速锁定时间
    map["lastUpdateTime"] = robot->lastUpdateTime;

    // 射击数据 (射速/初速度)
    map["muzzleVelocity"] = robot->muzzleVelocity;         // 初速度 m/s
    map["shootSpeedLimit"] = robot->shootSpeedLimit;       // 初速度上限 m/s
    map["tabShootSpeedLimit"] = static_cast<int>(robot->tabShootSpeedLimit);
    map["launchingFrequency"] = robot->launchingFrequency; // 射频 Hz

    // 等级和能量
    map["level"] = robot->level;
    map["power"] = robot->power;
    map["bufferEnergy"] = robot->bufferEnergy;
    map["maxBufferEnergy"] = robot->maxBufferEnergy;
    map["posX"] = robot->posX;
    map["posY"] = robot->posY;
    map["x"] = robot->posX;
    map["y"] = robot->posY;
    map["angle"] = robot->angle;
    map["isHighLight"] = robot->isHighLight > 0;
    map["hasVulnerability"] = robot->buffs.defenseOrVulnerability.level < 0;
    // 0x0204 增益：每台机器人各自的等级
    map["buffAttack"] = static_cast<int>(robot->buffs.attack.level);
    map["buffDefense"] = qMax(0, static_cast<int>(robot->buffs.defenseOrVulnerability.level));
    map["buffVulnerability"] = qMax(0, -static_cast<int>(robot->buffs.defenseOrVulnerability.level));
    map["buffCooling"] = static_cast<int>(robot->buffs.cooling.level);
    map["buffRecovery"] = static_cast<int>(robot->buffs.recovery.level);
    map["buffPower"] = static_cast<int>(robot->buffs.chassisPower.level);
    // 增益剩余时间（秒，协议 buff_left_time）
    map["buffAttackLeft"] = static_cast<int>(robot->buffs.attack.leftTimeAtSync);
    map["buffDefenseLeft"] =
        static_cast<int>(robot->buffs.defenseOrVulnerability.leftTimeAtSync);
    map["buffCoolingLeft"] = static_cast<int>(robot->buffs.cooling.leftTimeAtSync);
    map["buffRecoveryLeft"] = static_cast<int>(robot->buffs.recovery.leftTimeAtSync);
    map["buffPowerLeft"] = static_cast<int>(robot->buffs.chassisPower.leftTimeAtSync);
    map["heatCooling"] = robot->coolingValue;
    map["panelHp"] = panelHp;
    map["panelMaxHp"] = panelMaxHp;
    map["panelIsConnected"] = panelConnected;
    map["panelIsOffline"] = !panelConnected;
    map["panelIsDead"] = panelConnected && panelHp <= 0;
    map["panelLevel"] = panelLevel;
  } else {
    map["hp"] = 0;
    map["robotId"] = m_currentRobotId;
    map["maxHp"] = 100;
    map["isDead"] = true;
    map["isOffline"] = true;
    map["isClientConnected"] = false;
    map["isControllerConnected"] = false;
    map["status"] = static_cast<int>(RobotStatus::OFFLINE);
    map["isOutOfCombat"] = false;
    map["canRemoteHeal"] = false;
    map["canRemoteAmmo"] = false;
    map["canRemoteExchange"] = false;
    map["currentHeat"] = 0;
    map["heatLimit"] = 240;
    map["allowedAmmo17mm"] = 0;
    map["allowedAmmo42mm"] = 0;
    map["fortressBonusAmmo"] = 0;
    map["muzzleVelocity"] = 0.0;
    map["shootSpeedLimit"] = 25.0;
    map["tabShootSpeedLimit"] = 25;
    map["launchingFrequency"] = 0;
    map["level"] = 1;
    map["power"] = 0;
    map["bufferEnergy"] = 0;
    map["maxBufferEnergy"] = 60;
    map["posX"] = 0.0;
    map["posY"] = 0.0;
    map["x"] = 0.0;
    map["y"] = 0.0;
    map["angle"] = 0.0;
    map["isHighLight"] = false;
    map["hasVulnerability"] = false;
    map["heatCooling"] = 0;
    map["shooterLocked"] = false;
    map["shooterPermanentLocked"] = false;
    map["heatLockSeconds"] = 0;
    map["panelHp"] = 0;
    map["panelMaxHp"] = 0;
    map["panelIsConnected"] = false;
    map["panelIsOffline"] = true;
    map["panelIsDead"] = false;
    map["panelLevel"] = 0;
  }
  return map;
}

//获取增益
QVariantMap GameData::buffTimedData() const {
  const RobotData *robot = getCurrentRobot();

  QVariantMap result;
  //处理防御和负防御增益
  const auto *defenseOrVulnerability = timedBuffByType(robot, 2);
  const int defenseLevel =
      (defenseOrVulnerability && defenseOrVulnerability->level > 0)
          ? static_cast<int>(defenseOrVulnerability->level)
          : 0;
  const int vulnerabilityLevel =
      (defenseOrVulnerability && defenseOrVulnerability->level < 0)
          ? qAbs(static_cast<int>(defenseOrVulnerability->level))
          : 0;
  const int defenseOrVulnerabilityMaxTime =
      defenseOrVulnerability ? static_cast<int>(defenseOrVulnerability->maxTime) : 0;
  const int defenseOrVulnerabilityLeftTime =
      defenseOrVulnerability ? static_cast<int>(defenseOrVulnerability->leftTimeAtSync) : 0;

  result["attack"] = toBuffTimedVariant(1, timedBuffByType(robot, 1));
  result["defenseOrVulnerability"] = toBuffTimedVariant(2, timedBuffByType(robot, 2));
  result["defense"] =
      toBuffTimedVariant(2, defenseLevel, defenseOrVulnerabilityMaxTime,
                         defenseOrVulnerabilityLeftTime);
  result["vulnerability"] =
      toBuffTimedVariant(2, vulnerabilityLevel, defenseOrVulnerabilityMaxTime,
                         defenseOrVulnerabilityLeftTime);
  result["cooling"] = toBuffTimedVariant(3, timedBuffByType(robot, 3));
  result["chassisPower"] = toBuffTimedVariant(4, timedBuffByType(robot, 4));
  result["recovery"] = toBuffTimedVariant(5, timedBuffByType(robot, 5));
  result["remoteAmmo"] = toBuffTimedVariant(6, timedBuffByType(robot, 6));
  result["terrainPrewarn"] = toBuffTimedVariant(7, timedBuffByType(robot, 7));

  return result;
}

QVariantMap GameData::runeStatusData() const {
  const RobotData *robot = getCurrentRobot();
  const float displayAverageRings =
      std::isfinite(static_cast<double>(m_runeData.averageRings))
          ? m_runeData.averageRings
          : sanitizeFiniteRuneAverage(m_runeData.averageRings);

  QVariantMap result;
  result["status"] = m_runeData.status;
  result["activatedArms"] = m_runeData.activatedArms;
  result["averageRings"] = displayAverageRings;
  result["type"] = m_runeData.type;
  result["isActivatable"] = m_runeData.isActivatable;
  result["isRedTeam"] = robot ? (robot->team == TeamColor::RED)
                              : (m_currentRobotId < 100);
  result["totalRings"] =
      qRound(static_cast<double>(displayAverageRings) *
             static_cast<double>(m_runeData.activatedArms));//总环数


  return result;
}

QVariantMap GameData::dartMessageData() const {
  return m_dartMessageData;
}

/**
 * @brief 生成小地图机器人标记列表
 * @details 将所有在线机器人的位置、血量、队色等数据打包为 QVariantList 供 QML 使用。
 *          结构与 MiniMap.qml 的 markersModel 一致。
 */
QVariantList GameData::getMiniMapMarkers() const {
  QVariantList list;

  //归一化(当前协议传来已经是标准化，如需要这里可改为实际场地的大小)
  constexpr qreal kMapWidthM = 28.0;
  constexpr qreal kMapHeightM = 15.0;

  auto normalizeCoord = [](qreal value, qreal maxMeters) -> qreal {
    qreal normalized = value;
    // 兼容两种输入：已经是归一化(0~1) 或 以米为单位(0~地图尺寸)
    if (normalized > 1.0 || normalized < 0.0) {
      normalized = (maxMeters > 0.0) ? (normalized / maxMeters) : 0.0;
    }
    if (normalized < 0.0)
      normalized = 0.0;
    if (normalized > 1.0)
      normalized = 1.0;
    return normalized;
  };

  // 此处只统一坐标比例，地图原点和阵营朝向由展示层转换。
  for (const auto &robot : m_robots) {
    // 忽略未更新或从未出现过的机器人
    if (robot.posX == 0 && robot.posY == 0 && robot.angle == 0) continue;

    QVariantMap m;
    // 1->1, 101->8 的逻辑保持一致
    m["key"] = (robot.robotId > 7) ? (robot.robotId - 100 + 7) : robot.robotId;
    m["robotId"] = static_cast<int>(robot.robotId);
    m["isRed"] = (robot.team == TeamColor::RED);
    m["posX"] = normalizeCoord(robot.posX, kMapWidthM);
    m["posY"] = normalizeCoord(robot.posY, kMapHeightM);
    m["angle"] = robot.angle;
    m["isHighLight"] = robot.isHighLight;
    m["isDead"] = robot.currentHP <= 0;

    list.append(m);
  }
  return list;
}

/**
 * @brief 生成红方机器人列表（供 QML TabStatsPanel 使用）
 * @details 从内部 m_robots 数据中筛选红方机器人，并转换为 QVariantList。
 *          字段与 QML 一致：number, name, icon, currentHP, maxHP,
 *          chassisPower, heatLimit, heatCooling, shootSpeedLimit, level。
 */
QVariantList GameData::getRedRobotsDataQml() const {
  QVariantList list;

  // 2027 赛制：ID1=重装机器人（原英雄+工程合并），ID2=保留位，ID6=空中系统。
  auto typeName = [](RobotType t) -> QString {
    switch (t) {
    case RobotType::HERO: return "重装";
    case RobotType::ENGINEER: return ""; // 保留位无机器人
    case RobotType::INFANTRY_3:
    case RobotType::INFANTRY_4: return "步兵";
    case RobotType::AERIAL: return "空中系统";
    case RobotType::SENTRY: return "哨兵";
    default: return "机器人";
    }
  };
  for (const auto &robot : m_robots) {
    if (robot.team != TeamColor::RED) continue;
    const bool isConnected = robotConnectedForTab(robot);
    const bool useGlobalHp =
        robot.hasTabGlobalSnapshot && robot.tabGlobalCurrentHP > 0;
    const int maxHp = isConnected
                          ? static_cast<int>(robot.maxHP > 0
                                                 ? robot.maxHP
                                                 : robotTabDefaultMaxHp(robot.type))
                          : 0;
    const int level =
        isConnected ? std::max(1, static_cast<int>(robot.level)) : 0;
    QVariantMap m;
    m["number"] = static_cast<int>(robot.robotId);
    m["displayNumber"] = static_cast<int>(robot.robotId % 100);                  // 红方号码（1-7）
    m["displayNumber"] = static_cast<int>(robot.robotId % 100);
    m["name"] = typeName(robot.type);                               // 中文类型名
    m["icon"] = robotTabAvatarSource(robot);                        // 红方头像
    m["currentHP"] = isConnected
                         ? static_cast<int>(useGlobalHp
                                                ? robot.tabGlobalCurrentHP
                                                : robot.currentHP)
                         : 0;             // 当前血量
    m["maxHP"] = maxHp;                                                              // 最大血量
    m["chassisPower"] = isConnected ? static_cast<int>(robot.maxPower) : 0;           // 底盘功率上限
    m["heatLimit"] = isConnected ? static_cast<int>(robot.heatLimit) : 0;             // 热量上限
    m["heatCooling"] = isConnected ? static_cast<int>(robot.coolingValue) : 0;        // 热量冷却
    m["shootSpeedLimit"] = isConnected
                               ? static_cast<int>(robot.tabShootSpeedLimit > 0
                                                      ? robot.tabShootSpeedLimit
                                                      : robotTabShootSpeedLimit(robot.type))
                               : 0; // 射速上限（m/s）
    m["level"] = level;                                                               // 等级
    m["isConnected"] = isConnected;
    list.append(m);
  }

  return list;
}

/**
 * @brief 生成蓝方机器人列表（供 QML TabStatsPanel 使用）
 * @details 与红方同逻辑，但号码为 robotId % 100，图标使用蓝方前缀。
 */
QVariantList GameData::getBlueRobotsDataQml() const {
  QVariantList list;

  // 2027 赛制：ID1=重装机器人（原英雄+工程合并），ID2=保留位，ID6=空中系统。
  auto typeName = [](RobotType t) -> QString {
    switch (t) {
    case RobotType::HERO: return "重装";
    case RobotType::ENGINEER: return ""; // 保留位无机器人
    case RobotType::INFANTRY_3:
    case RobotType::INFANTRY_4:return "步兵";
    case RobotType::AERIAL: return "空中系统";
    case RobotType::SENTRY: return "哨兵";
    default: return "机器人";
    }
  };
  for (const auto &robot : m_robots) {
    if (robot.team != TeamColor::BLUE) continue;
    const bool isConnected = robotConnectedForTab(robot);
    const bool useGlobalHp =
        robot.hasTabGlobalSnapshot && robot.tabGlobalCurrentHP > 0;
    const int maxHp = isConnected
                          ? static_cast<int>(robot.maxHP > 0
                                                 ? robot.maxHP
                                                 : robotTabDefaultMaxHp(robot.type))
                          : 0;
    const int level =
        isConnected ? std::max(1, static_cast<int>(robot.level)) : 0;
    QVariantMap m;
    m["number"] = static_cast<int>(robot.robotId);
    m["name"] = typeName(robot.type);
    m["icon"] = robotTabAvatarSource(robot);                         // 蓝方头像
    m["currentHP"] = isConnected
                         ? static_cast<int>(useGlobalHp
                                                ? robot.tabGlobalCurrentHP
                                                : robot.currentHP)
                         : 0;
    m["maxHP"] = maxHp;
    m["chassisPower"] = isConnected ? static_cast<int>(robot.maxPower) : 0;
    m["heatLimit"] = isConnected ? static_cast<int>(robot.heatLimit) : 0;
    m["heatCooling"] = isConnected ? static_cast<int>(robot.coolingValue) : 0;
    m["shootSpeedLimit"] = isConnected
                               ? static_cast<int>(robot.tabShootSpeedLimit > 0
                                                      ? robot.tabShootSpeedLimit
                                                      : robotTabShootSpeedLimit(robot.type))
                               : 0; // 射速上限（m/s）
    m["level"] = level;
    m["isConnected"] = isConnected;
    list.append(m);
  }

  return list;
}


/**
 * @brief 红/蓝方总伤害
 */
int GameData::redTotalDamage() const { return static_cast<int>(m_redTeamStats.totalDamageDealt); }
int GameData::blueTotalDamage() const { return static_cast<int>(m_blueTeamStats.totalDamageDealt); }

/**
 * @brief 飞镖命中统计（协议接入前返回占位值）
 */
int GameData::redDartHits() const { return m_redDartHits; }   // 红方飞镖命中次数（累计）
int GameData::blueDartHits() const { return m_blueDartHits; }  // 蓝方飞镖命中次数（累计）
int GameData::dartTotal() const { return RM::Dart::dartTotal; }

/**
 * @brief ~ 面板伤害统计访问器
 */
QVariantList GameData::getModuleData() const {
  QVariantList list;
  for (const auto &module : m_moduleStatus) {
    QVariantMap m;
    m["name"] = QString::fromUtf8(module.moduleName);
    m["online"] = static_cast<bool>(module.isOnline);
    list.append(m);
  }
  return list;
}

/**
 * @brief 获取模块状态整数数组 (0=在线, 1=离线)
 * @details 供 LeftBottomPanel 的模块状态指示灯使用。
 *          对应顺序: 机器人, 遥控器, 自定义, 图传, RFID, 模块, UWB, 底盘, 17mm, 42mm??
 */
QVariantList GameData::moduleStates() const {
  QVariantList list;
  // 预填充 10 个离线状态 (1 代表离线/异常，0 代表正常)
  for (int i = 0; i < 10; ++i)
    list.append(1);

  // 如果没有收到 RobotModuleStatus，直接返回全离线。
  if (m_robotModuleStatusMap.isEmpty())
    return list;

  // RobotModuleStatus 协议字段语义是 1=在线、0=离线；LeftBottom 灯位沿用旧语义 0=在线、1=离线。
  auto legacyState = [this](const char *fieldName) -> int {
    return m_robotModuleStatusMap.value(QString::fromLatin1(fieldName), 0).toUInt() == 1 ? 0 : 1;
  };

  // 机器人、遥控器、底盘当前没有对应 RobotModuleStatus 字段，按离线保留默认值。

  list[3]=legacyState("video_transmission");     // 图传
  list[4]=legacyState("rfid");                   // RFID识别
  // 模块：沿用 ~ 面板模块明细，只要有一项离线/缺字段就是异常。
  int moduleStatus = 0;
  for (const auto &module : m_moduleStatus) {
    if (!module.isOnline) {
      moduleStatus = 1;
      break;
    }
  }
  list[5]=moduleStatus;                         // 模块
  list[6]=legacyState("uwb");                   // UWB


  return list;
}

int GameData::damage17mm() const { return static_cast<int>(m_injury17mm); }
int GameData::damage42mm() const { return static_cast<int>(m_injury42mm); }
int GameData::damageCollision() const { return static_cast<int>(m_injuryCollision); }
int GameData::damageOffline() const { return static_cast<int>(m_injuryOffline); }
int GameData::damageWarning() const { return static_cast<int>(m_injuryWarning); }

static inline int pct(quint32 part, quint32 total) {
  if (total == 0) return 0;
  return static_cast<int>((part * 100) / total);
}
int GameData::damage17mmPercent() const { return pct(m_injury17mm, m_injuryTotal); }
int GameData::damage42mmPercent() const { return pct(m_injury42mm, m_injuryTotal); }
int GameData::damageCollisionPercent() const { return pct(m_injuryCollision, m_injuryTotal); }
int GameData::damageOfflinePercent() const { return pct(m_injuryOffline, m_injuryTotal); }
int GameData::damageWarningPercent() const { return pct(m_injuryWarning, m_injuryTotal); }

/**
 * @brief 机器人复活后重置 ~ 面板伤害统计与比例
 * @details 清零 RobotInjuryStat 映射的所有类别，并触发界面刷新。
 */
void GameData::resetInjuryStatsOnRespawn() {
  m_injuryTotal = 0;
  m_injury17mm = 0;
  m_injury42mm = 0;
  m_injuryCollision = 0;
  m_injuryOffline = 0;
  m_injuryWarning = 0;
  emit injuryStatsUpdated();
  emitDataChanged();
}

/**
 * @brief 更新机器人数据
 * @details 根据接收到的 Protobuf 消息更新指定机器人的状态。
 * @param data Protobuf 格式的机器人状态消息
 */
void GameData::updateRobotData(const robomaster::RobotStatus &data) {
    quint8 id = data.id();

    // 1. 确定目标机器人
    // 如果是特殊 ID (0/200/201)，则目标明确为"本机"
    bool isSelfUpdate = (id == 0 || id == 200 || id == 201);
    quint8 targetId = isSelfUpdate ? m_currentRobotId : id;

    RobotData *robot = findRobotById(targetId);
    if (!robot) return;

    // 2. 根据包类型/ID更新数据

    //非全量数据
    // [0x0202]枪口当前热量、底盘缓冲能量(ID=0)
    if (id == 0) {
        // 更新当前热量
        updateRobotHeat(targetId, data.heat());
        // 如果有底盘功率和缓冲能量数据
        if (data.buffer_energy() > 0 || data.chassis_power() > 0) {
            robot->isClientConnected = true;
            robot->power = static_cast<quint16>(data.chassis_power());
            robot->bufferEnergy = data.buffer_energy();
            robot->currentChassisEnergy = robot->power;
        }
    }
    // [0x0208] 弹量数据(ID=200)
    else if (id == 200) {
        robot->isClientConnected = true;
        robot->allowedAmmo17mm = static_cast<quint16>(data.allowed_ammo_17mm());
        robot->allowedAmmo42mm = static_cast<quint16>(data.allowed_ammo_42mm());
        robot->fortressBonusAmmo = static_cast<quint16>(data.fortress_ammo());
    }
    // [0x0207] 射击数据(ID=201)
    else if (id == 201) {
        robot->isClientConnected = true;
        robot->firerate = data.muzzle_velocity();
      // SHOOT_DATA 包携带的是初速度（initial_speed，m/s），
      // 应写入 muzzleVelocity 而不是 firerate（发/秒）。
      robot->muzzleVelocity = data.muzzle_velocity();
        robot->shootSpeedLimit = robotShootSpeedLimit(robot->type);
        robot->tabShootSpeedLimit = robotTabShootSpeedLimit(robot->type);
        // 射击包只刷新初速度和上限，不在此处触发超限判定。
    }
    // [0x0201] RobotStatus (常规包)
    else {
        // 调用全量更新逻辑
        updateStandardStatus(robot, data);

        // 常规包也可能包含射速(虽然通常为0)，如果有则检查
        // 但根据协议定义，0x0201不含射速，这里仅作防御性编程
        if (data.muzzle_velocity() > 0) {
             robot->muzzleVelocity = data.muzzle_velocity();
             checkSpeedLimit(robot, false); // 更新射速上限，但不触发判罚逻辑
        }
        //根据id修改对应的type，防止传入的type错误
        switch(id%100){
          case 1:
              robot->type = RobotType::HERO;
              break;
          case 2:
              robot->type = RobotType::ENGINEER;
              break;
          case 3:
              robot->type = RobotType::INFANTRY_3;
              break;
          case 4:
              robot->type = RobotType::INFANTRY_4;
              break;
          case 6:
              robot->type = RobotType::AERIAL;
              break;
          case 7:
              robot->type = RobotType::SENTRY;
              break;
          }
        robot->shootSpeedLimit = robotShootSpeedLimit(robot->type);
        robot->tabShootSpeedLimit = robotTabShootSpeedLimit(robot->type);

    }

    emit robotDataUpdated(targetId);
    if (targetId == m_currentRobotId) {
        emit myRobotUpdated();
    }
    emitDataChanged();
}

/**
 * @brief 更新基地数据
 * @param data 基地血量数据
 */
/*
void GameData::updateBaseData(const BaseHealthData &data) {
  TeamColor team = static_cast<TeamColor>(data.team);
  if (team == TeamColor::RED) {
    m_redBase.currentHP = data.currentHP;
    m_redBase.maxHP = data.maxHP;
    m_redBase.virtualShield = data.virtualShield;
    m_redBase.isInvincible = data.isInvincible;
    m_redBase.status = data.status; // 更新基地状态
    m_redBase.lastUpdateTime = QDateTime::currentDateTime();
  } else {
    m_blueBase.currentHP = data.currentHP;
    m_blueBase.maxHP = data.maxHP;
    m_blueBase.virtualShield = data.virtualShield;
    m_blueBase.isInvincible = data.isInvincible;
    m_blueBase.status = data.status; // 更新基地状态
    m_blueBase.lastUpdateTime = QDateTime::currentDateTime();
  }
  emit baseHealthUpdated(team);
  emitDataChanged();
}
*/

void GameData::updateOutpostHealth(TeamColor team, quint16 currentHP) {
  OutpostData &outpost =
      (team == TeamColor::RED) ? m_redOutpostData : m_blueOutpostData;

  quint16 prevHP = outpost.currentHP;
  outpost.currentHP = currentHP;
  outpost.isDestroyed = (currentHP == 0);
  outpost.lastUpdateTime = QDateTime::currentDateTime();

  emit outpostHealthUpdated(team);
  emitDataChanged();
}

// 基础状态更新

void GameData::updateBaseHP(TeamColor team, quint16 hp) {
    BaseData &base = (team == TeamColor::RED) ? m_redBase : m_blueBase;
    quint16 prevHP = base.currentHP;
    base.currentHP = hp;
    base.lastUpdateTime = QDateTime::currentDateTime();
    trackAllyBaseHealthDropAlert(team, hp, base.lastUpdateTime.toMSecsSinceEpoch());

    // 当血量从 >0 变为 0 时，触发击毁相关信号
    if (prevHP > 0 && hp == 0) {
        // 目前暂无专门的 baseDestroyed 信号，维持 baseHealthUpdated
    }

    emit baseHealthUpdated(team);
}

void GameData::trackAllyBaseHealthDropAlert(TeamColor team, quint16 hp, qint64 nowMs) {
  const bool allyIsRed = m_currentRobotId < 100;
  const TeamColor allyTeam = allyIsRed ? TeamColor::RED : TeamColor::BLUE;
  if (team != allyTeam) {
    return;
  }

  QList<BaseHealthSample> &samples =
      (team == TeamColor::RED) ? m_redBaseHealthSamples : m_blueBaseHealthSamples;

  samples.append(BaseHealthSample{nowMs, hp});
  while (samples.size() > 1 && samples.first().timestampMs < nowMs - 2000) {
    samples.removeFirst();
  }

  const BaseHealthSample *referenceSample = nullptr;
  for (const BaseHealthSample &sample : samples) {
    if (sample.timestampMs <= nowMs - 1000) {
      referenceSample = &sample;
    } else {
      break;
    }
  }
  if (!referenceSample) {
    return;
  }

  const int hpDrop = static_cast<int>(referenceSample->hp) - static_cast<int>(hp);
  if (hpDrop < 15) {
    return;
  }

  if (m_allyBaseLastDropAlertMs > 0 && nowMs - m_allyBaseLastDropAlertMs < 5000) {
    return;
  }

  m_allyBaseLastDropAlertMs = nowMs;
  emit allyBaseHealthDropAlertTriggered();
}

void GameData::updateBaseStatus(TeamColor team, quint8 status) {
    BaseData &base = (team == TeamColor::RED) ? m_redBase : m_blueBase;
    bool &statusObserved = (team == TeamColor::RED)
                               ? m_redBaseStatusObserved
                               : m_blueBaseStatusObserved;
    const bool wasObserved = statusObserved;
    quint8 prevStatus = base.status;
    base.status = status;
    statusObserved = true;

    // 0：无敌；1：护盾关闭；2：装甲展开。
    base.isInvincible = (status == 0);
    base.lastUpdateTime = QDateTime::currentDateTime();

    if (prevStatus != status) {
        const TeamColor allyTeam =
            m_currentRobotId >= 100 ? TeamColor::BLUE : TeamColor::RED;
        if (wasObserved && status == 2 && team == allyTeam &&
            m_gameState.gameProgress == GameStage::BATTLE) {
            emit allyBaseArmorOpenedTriggered();
        }

        // 当状态从 0 变为非 0 时，或者发生改变时，通知 UI
        // BattleMessageWidget 通过 showBaseStatusChange 展示状态变化。
        // 仅在非初始状态或有意义的变化时发送
        if (status > 0 || prevStatus > 0) {
            emit baseStatusChanged(team == TeamColor::RED, status);
        }
        emit baseHealthUpdated(team);
    }
}

void GameData::updateOutpostHP(TeamColor team, quint16 hp) {
    OutpostData &outpost = (team == TeamColor::RED) ? m_redOutpostData : m_blueOutpostData;
    outpost.currentHP = hp;
    outpost.lastUpdateTime = QDateTime::currentDateTime();
    trackAllyOutpostHealthDropAlert(team, hp, outpost.lastUpdateTime.toMSecsSinceEpoch());

    // 仅更新血量，状态流转和摧毁判定完全交给 updateOutpostStatus (MQTT)
    // 注意：这里不再设置 isDestroyed，因为 isDestroyed 现在应当与 status 强绑定

    emit outpostHealthUpdated(team);
}

void GameData::trackAllyOutpostHealthDropAlert(TeamColor team, quint16 hp, qint64 nowMs) {
  const bool allyIsRed = m_currentRobotId < 100;
  const TeamColor allyTeam = allyIsRed ? TeamColor::RED : TeamColor::BLUE;
  if (team != allyTeam) {
    return;
  }

  QList<OutpostHealthSample> &samples =
      (team == TeamColor::RED) ? m_redOutpostHealthSamples : m_blueOutpostHealthSamples;

  samples.append(OutpostHealthSample{nowMs, hp});
  while (samples.size() > 1 &&
         samples.first().timestampMs <
             nowMs - RM::Outpost::HEALTH_DROP_ALERT_SAMPLE_RETENTION_MS) {
    samples.removeFirst();
  }

  const OutpostHealthSample *referenceSample = nullptr;
  for (const OutpostHealthSample &sample : samples) {
    if (sample.timestampMs <=
        nowMs - RM::Outpost::HEALTH_DROP_ALERT_WINDOW_MS) {
      referenceSample = &sample;
    } else {
      break;
    }
  }
  if (!referenceSample) {
    return;
  }

  const int hpDrop = static_cast<int>(referenceSample->hp) - static_cast<int>(hp);
  if (hpDrop < RM::Outpost::HEALTH_DROP_ALERT_THRESHOLD) {
    return;
  }

  // B 距上次有效提示 A 不足 15 秒时，直接丢弃 B，
  // 且不用 B 覆盖 A；下一个候选仍与 A 比较。
  if (m_allyOutpostLastAcceptedAlertMs > 0 &&
      nowMs - m_allyOutpostLastAcceptedAlertMs <
          RM::Outpost::HEALTH_DROP_ALERT_COOLDOWN_MS) {
    return;
  }

  m_allyOutpostLastAcceptedAlertMs = nowMs;
  emit allyOutpostHealthDropAlertTriggered();
}

void GameData::updateOutpostStatus(TeamColor team, quint8 status) {
    OutpostData &outpost = (team == TeamColor::RED) ? m_redOutpostData : m_blueOutpostData;
    quint8 prevStatus = outpost.status;
    outpost.status = status;
    outpost.lastUpdateTime = QDateTime::currentDateTime();

    // 根据状态更新 isDestroyed 标记
    // 3:被击毁不可重建, 4:被击毁可重建, 5:被击毁重建中
    bool currentDestroyed = (status == 3 || status == 4 || status == 5);
    outpost.isDestroyed = currentDestroyed;

    // 重建次数追踪: 状态 5(重建中)→存活(0/1/2) = 完成一次重建, 次数-1
    if (prevStatus == 5 && status >= 0 && status <= 2) {
      if (outpost.rebuildCount > 0) {
        outpost.rebuildCount--;
      }
    }

    if (prevStatus != status) {
        emit outpostStatusChanged(team == TeamColor::RED, status);
        emit outpostHealthUpdated(team);
        emit outpostRebuildCountChanged();
    }
}

// --------------------------------------------------
//旧UDP绑定相关代码，统一更改为以-internal为后缀

void GameData::updateGlobalUnitStatusInternal(const robomaster::GlobalUnitStatusInternal &data) {
  // 1. 更新红方基地
  updateBaseHP(TeamColor::RED, data.red_base_health());
  updateBaseStatus(TeamColor::RED, data.red_base_status());
  // 红方虚拟护盾
  m_redBase.virtualShield = static_cast<quint16>(data.red_base_shield());

  // 2. 更新蓝方基地
  updateBaseHP(TeamColor::BLUE, data.blue_base_health());
  updateBaseStatus(TeamColor::BLUE, data.blue_base_status());
  // 蓝方虚拟护盾
  m_blueBase.virtualShield = static_cast<quint16>(data.blue_base_shield());

  // 3. 更新红方前哨站
  updateOutpostHP(TeamColor::RED, data.red_outpost_health());
  updateOutpostStatus(TeamColor::RED, data.red_outpost_status());

  // 4. 更新蓝方前哨站
  updateOutpostHP(TeamColor::BLUE, data.blue_outpost_health());
  updateOutpostStatus(TeamColor::BLUE, data.blue_outpost_status());

  // 5. 更新双方机器人
  auto updateRobots = [this](const auto &healthList, TeamColor team) {
    // 协议字段顺序：重装、保留位（2027 无机器人，findRobotById 会跳过）、
    // 步兵 3、步兵 4、空中系统、哨兵。
    // 旧版五项列表没有空中系统槽位，需要单独兼容。
    int robotIds[] = {1, 2, 3, 4, 6, 7};
    int baseId = (team == TeamColor::BLUE) ? 100 : 0;

    for (int i = 0; i < healthList.size(); ++i) {
      if (i >= 6) break;

      // 五项列表使用 {1,2,3,4,7}，六项列表使用 {1,2,3,4,6,7}。
      int typeId = 0;
      if (healthList.size() == 5) {
           int typeIds[] = {1, 2, 3, 4, 7};
           if (i < 5) typeId = typeIds[i];
      } else {
           if (i < 6) typeId = robotIds[i];
      }

      if (typeId == 0) continue;

      int finalId = baseId + typeId;
      RobotData *robot = findRobotById(finalId);
      if (robot) {
        quint16 prevHP = robot->currentHP;
        robot->currentHP = healthList[i];
        robot->currentRoundMaxHP =
            qMax(robot->currentRoundMaxHP, robot->currentHP);
        robot->lastUpdateTime = QDateTime::currentDateTime();

        // GlobalUnitStatus 是血量快照，不代表该机器人已经进入赛事引擎列表。
        // 顶部机器人列表的展示资格必须来自 RobotStaticStatus.field_state。
        if (robot->isClientConnected || robot->isControllerConnected) {
          robot->status = robot->currentHP > 0 ? RobotStatus::NORMAL
                                               : RobotStatus::DESTROYED;
        }

        if (robot->currentHP < prevHP && prevHP > 0) {
          robot->isOutOfCombat = false;
          robot->lastDamageTime = QDateTime::currentDateTime();
        }
        emit robotDataUpdated(finalId);
      }
    }
  };

  updateRobots(data.red_robot_health(), TeamColor::RED);
  updateRobots(data.blue_robot_health(), TeamColor::BLUE);

  // 6. 更新双方累计伤害
  m_redTeamStats.totalDamageDealt = data.total_damage_red();
  m_blueTeamStats.totalDamageDealt = data.total_damage_blue();
  emit injuryStatsUpdated();

  emitDataChanged();
}

void GameData::updateRobotStaticStatus(const robomaster::RobotStaticStatus &data) {
  //MQTT协议绑定
  const RobotType parsedType =
      robotTypeFromProtocolId(data.robot_id(), data.robot_type());
  if (parsedType == RobotType::DART) {
    const bool newDartOnline = (data.connection_state() == 1);
    const bool changed = (!m_hasDartRobotConnectionState) ||
                         (m_dartRobotOnline != newDartOnline);
    m_hasDartRobotConnectionState = true;
    m_dartRobotOnline = newDartOnline;
    qInfo() << "[DartDebug] GameData: RobotStaticStatus(DART)"
            << "robotId=" << data.robot_id()
            << "connection_state=" << data.connection_state()
            << "online=" << m_dartRobotOnline;
    if (changed) {
      emit siloStatusChanged();
    }
  }

  // 1. 更新机器人静态数据
  int robotId = data.robot_id();
  RobotData *robot = findRobotById(robotId);
  if (!robot) {
    qWarning() << "[RobotStaticStatus] Unknown robot id=" << robotId
               << "type=" << static_cast<int>(parsedType)
               << "connection_state=" << data.connection_state()
               << "field_state=" << data.field_state()
               << "alive_state=" << data.alive_state();
    return;
  }

  //当等级发生变化时，发出系统消息
  if (robot->level != data.level() && data.level()!=0) {
    addSystemMessage(
                  QStringLiteral("当前机器人已升到%1级")
                      .arg(data.level()),
                  "#60D8B7");
  }

  if (robot) {
    robot->robotId = robotId;
    robot->team = (robotId >= 100) ? TeamColor::BLUE : TeamColor::RED;
    robot->type = parsedType;
    robot->level = static_cast<quint8>(data.level());
    robot->maxHP = static_cast<quint16>(data.max_health());
    robot->currentRoundMaxHP = qMax(robot->currentRoundMaxHP, robot->maxHP);
    robot->heatLimit = static_cast<quint16>(data.max_heat());
    robot->coolingValue = static_cast<quint16>(data.heat_cooldown_rate());
    robot->maxPower = static_cast<quint16>(data.max_power());
    robot->maxBufferEnergy = static_cast<quint16>(data.max_buffer_energy());
    robot->maxChassisEnergy = static_cast<quint16>(data.max_chassis_energy());
    robot->shooterPerformanceSelection =
        static_cast<quint8>(data.performance_system_shooter());
    robot->chassisPerformanceSelection =
        static_cast<quint8>(data.performance_system_chassis());
    const bool previousEngineConnected =
        robot->isClientConnected || robot->isControllerConnected;
    const RobotStatus previousStatus = robot->status;
    const bool engineConnected = (data.connection_state() != 0);
    robot->tabStaticConnected = (data.connection_state() == 1);
    robot->isClientConnected = engineConnected;
    robot->isControllerConnected = engineConnected;
    robot->chassisEnabled = (robot->chassisPerformanceSelection != 0);
    robot->shooterLocked = (robot->shooterPerformanceSelection == 0);

    // RobotStaticStatus 只要下发就说明机器人在场内已注册。
    // connection_state=0 只表示硬件连接暂时断开，不应直接标记为 OFFLINE。
    // 只有 field_state==1（不在场地清单中）才是真正的离线。
    // currentHP==0 不作为 DESTROYED 条件：非当前机器人的 HP 来自 RobotDynamicStatus
    // 而它只更新 m_currentRobotId，队友机器人只靠 alive_state 判断存亡。
    if (data.field_state() == 1) {
      robot->status = RobotStatus::OFFLINE;
    } else if (data.alive_state() == 2) {
      robot->status = RobotStatus::DESTROYED;
    } else {
      robot->status = RobotStatus::NORMAL;
    }

    if (previousEngineConnected != engineConnected ||
        previousStatus != robot->status) {
      qInfo() << "[RobotStaticStatus] bot=" << robotId
              << "conn=" << data.connection_state()
              << "field=" << data.field_state()
              << "alive=" << data.alive_state()
              << "status=" << static_cast<int>(robot->status);
    }

    robot->lastUpdateTime = QDateTime::currentDateTime();
    checkHeatLimit(robot);

    emit robotDataUpdated(robotId);
    if (robotId == m_currentRobotId) {
      emit myRobotUpdated();
    }
    emitDataChanged();

}
}

void GameData::updateRobotDynamicStatus(const robomaster::RobotDynamicStatus &data) {
  //默认时当前机器人
  int robotId = m_currentRobotId;
  RobotData *robot = findRobotById(robotId);
  if (!robot) {
    return;
  }

  robot->shootSpeedLimit = robotShootSpeedLimit(robot->type);
  robot->tabShootSpeedLimit = robotTabShootSpeedLimit(robot->type);
  robot->isClientConnected = true;
  robot->currentHP = static_cast<quint16>(data.current_health());
  robot->currentRoundMaxHP = qMax(robot->currentRoundMaxHP, robot->currentHP);
  {
    const QDateTime now = QDateTime::currentDateTime();
    const bool recentlyOverridden =
        m_lastLocalHeatSet.isValid() && (m_lastLocalHeatSet.msecsTo(now) < 1500);
    if (!recentlyOverridden) {
      robot->currentHeat = static_cast<quint16>(data.current_heat());
      if (robot->currentHeat <= 0) {
        robot->isHeatOverLimit = false;
      }
    }
  }
  robot->firerate = static_cast<quint16>(data.last_projectile_fire_rate());
  robot->launchingFrequency =
      static_cast<quint16>(data.last_projectile_fire_rate());
  robot->currentChassisEnergy =
      static_cast<quint16>(data.current_chassis_energy());
  robot->power = robot->currentChassisEnergy;
  robot->bufferEnergy = static_cast<quint16>(data.current_buffer_energy());
  const quint64 currentExperience = data.current_experience();
  const quint64 experienceForUpgrade = data.experience_for_upgrade();
  robot->experience =
      static_cast<quint16>(qMin<quint64>(currentExperience, 65535ull));
  robot->maxExperience = static_cast<quint16>(
      qMin<quint64>(currentExperience + experienceForUpgrade, 65535ull));
  if (robotId == 1 || robotId == 101) {
    robot->allowedAmmo42mm = static_cast<quint16>(data.remaining_ammo());
  } else {
    robot->allowedAmmo17mm = static_cast<quint16>(data.remaining_ammo());
  }
  robot->isOutOfCombat = data.is_out_of_combat();
  robot->canRemoteHeal = data.can_remote_heal();
  robot->canRemoteAmmo = data.can_remote_ammo();
  robot->lastUpdateTime = QDateTime::currentDateTime();
  robot->outOfCombatCountdown = data.out_of_combat_countdown();

  if (robot->currentHP == 0) {
    robot->status = RobotStatus::DESTROYED;
  } else if (robot->status == RobotStatus::DESTROYED ||
             robot->status == RobotStatus::OFFLINE) {
    robot->status = RobotStatus::NORMAL;
  }

  emitDataChanged();
  emit myRobotUpdated();
  emit robotDataUpdated(robotId);

  if (!robot->isOutOfCombat) {
    robot->lastDamageTime = QDateTime::currentDateTime();
  }

  checkHeatLimit(robot);
  if(data.current_health() <= 0){
    //更新小地图上机器人显示状态
    emit robotPositionUpdated(robotId, 0, 0, 0, false);
  }
}

bool GameData::isRobotConnected(int robotId) const {
  const RobotData *r = getRobotById(static_cast<quint8>(robotId));
  if (!r) return false;
  return r->isClientConnected || r->isControllerConnected;
}

bool GameData::isAerialConnected() const {
  // 找到与当前选中机器人同队的 AERIAL 类型机器人并判断其连接状态
  const RobotData *current = getCurrentRobot();
  TeamColor team = TeamColor::RED;
  if (current)
    team = current->team;

  for (const RobotData &r : m_robots) {
    if (r.team == team && r.type == RobotType::AERIAL) {
      return r.isClientConnected || r.isControllerConnected;
    }
  }
  return false;
}

bool GameData::isSiloConnected() const {
  // 优先使用 RobotModuleStatus（如果上报了与飞镖相关的模块字段）
  // 在 m_robotModuleStatusMap 中，约定值为 0=在线, 1=离线
  if (m_robotModuleStatusMap.contains("dart")) {
    return (m_robotModuleStatusMap.value("dart").toInt() == 0);
  }

  // 次优先：使用 RobotStaticStatus 中飞镖机器人的连接态。
  if (m_hasDartRobotConnectionState) {
    return m_dartRobotOnline;
  }

  // 如果存在类型为 DART 的机器人，则基于 RobotStaticStatus.connection_state 判断
  for (const RobotData &r : m_robots) {
    if (r.type == RobotType::DART) {
      if (r.isClientConnected || r.isControllerConnected)
        return true;
    }
  }

  // 回退到 DartSelectTargetStatusSync 的最近心跳窗口判断（保持向后兼容）
  if (m_lastSiloUpdateMs <= 0) {
    return false;
  }

  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  return (now - m_lastSiloUpdateMs) < 5000;
}

// 将裁判系统事件转换为己方视角的状态更新和播报。
void GameData::eventInfo(const robomaster::Event &data) {
  // 获取当前机器人所属阵营
  const RobotData *currentRobot = getCurrentRobot();
  const TeamColor currentTeam = currentRobot ? currentRobot->team : TeamColor::RED;

  const int eventId = data.event_id();
  const int runeType = currentRuneType();
  const QString param = QString::fromStdString(data.param()).trimmed();
  switch (eventId) {
  case 1: {
      const QString p = param;
      QStringList parts = p.split(",");
      if (parts.size() == 2) {
          bool ok1 = false;
          bool ok2 = false;
          quint8 victimId = parts[0].toUInt(&ok1);
          quint8 killerId = parts[1].toUInt(&ok2);
          if (ok1 && ok2) {
              recordKill(killerId, victimId);

              const TeamColor killerTeam =
                  killerId >= 100 ? TeamColor::BLUE : TeamColor::RED;
              const QString killerTeamText =
                  killerTeam == TeamColor::RED ? QStringLiteral("红方")
                                               : QStringLiteral("蓝方");
              const TeamColor victimTeam =
                  victimId >= 100 ? TeamColor::BLUE : TeamColor::RED;
              const QString victimTeamText =
                  victimTeam == TeamColor::RED ? QStringLiteral("红方")
                                               : QStringLiteral("蓝方");
              const QString messageColor =
                  victimTeam == currentTeam ? QStringLiteral("#d52424")
                                            : QStringLiteral("#60D8B7");

              if(killerId == victimId || killerId % 100 == 10 ){
                addSystemMessage(
                  QStringLiteral("%1%2机器人阵亡")
                      .arg(killerTeamText, getRobotName(killerId)),
                  messageColor);
              }
              else{
                addSystemMessage(
                    QStringLiteral("%1%2机器人击毁了%3%4机器人")
                        .arg(killerTeamText, getRobotName(killerId),
                            victimTeamText, getRobotName(victimId)),
                    messageColor);
                }
          }
      }
      break;
  }
  case 2: {
      bool ok = false;
      const uint targetId = param.toUInt(&ok);
      if (ok) {
          if (targetId == 11) {
              m_redOutpostData.currentHP = 0;
              m_redOutpostData.isDestroyed = true;
              m_redOutpostData.lastUpdateTime = QDateTime::currentDateTime();
              emit outpostDestroyed(true);
              emit outpostHealthUpdated(TeamColor::RED);
              emitDataChanged();
          } else if (targetId == 111) {
              m_blueOutpostData.currentHP = 0;
              m_blueOutpostData.isDestroyed = true;
              m_blueOutpostData.lastUpdateTime = QDateTime::currentDateTime();
              emit outpostDestroyed(false);
              emit outpostHealthUpdated(TeamColor::BLUE);
              emitDataChanged();
          }
      }

      //当前前哨战阵营
      TeamColor outpostTeam = (targetId == 11) ? TeamColor::RED : (targetId == 111) ? TeamColor::BLUE : currentTeam;
      addSystemMessage(QStringLiteral("%1方前哨站被摧毁")
          .arg((targetId == 11) ? QStringLiteral("红") : (targetId == 111) ? QStringLiteral("蓝") : QStringLiteral("未知")),
          outpostTeam == currentTeam ?  "#d52424" :"#60D8B7" );
      break;
  }
  case 3: {
      const QString p = param;
      QStringList parts = p.split(",");
      if (!parts.isEmpty()) {
          bool ok = false;
          int activatedArms = parts[0].trimmed().toInt(&ok);
          if (ok && m_runeData.activatedArms != activatedArms) {
          const int previousStatus = m_runeData.status;
              m_runeData.activatedArms = activatedArms;
          if (activatedArms > 0 && previousStatus < 2 && m_gameState.gameTime > 0) {
            m_runeData.activationStartRemainingTime = m_gameState.gameTime;
          }
          if (activatedArms <= 0) {
            m_runeData.activationStartRemainingTime = -1;
          }
          // 尝试解析随后的每组数据（平均环数与增量）
          m_runeData.groupAverageRings.clear();
          m_runeData.groupDeltas.clear();
          for (int i = 1; i < parts.size(); ) {
            bool okAvg = false;
            float avg = parts[i].trimmed().toFloat(&okAvg);
            int delta = 0;
            if (i + 1 < parts.size()) {
              bool okDelta = false;
              delta = parts[i + 1].trimmed().toInt(&okDelta);
              // 增量格式无效时沿用默认值 0。
            }
            if (okAvg) {
              m_runeData.groupAverageRings.append(avg);
              m_runeData.groupDeltas.append(delta);
            }
            i += 2;
          }
          emit runeStatusChanged(m_runeData);
              notifyRuneStatusChanged();
          }
      }
      break;
  }
  case 4: {
      bool ok = false;
      const int protocolRuneType = QString::fromStdString(data.param()).toInt(&ok);
      const int resolvedRuneType = ok ? ((protocolRuneType == 2) ? 1 : 0) : runeType;
      if (m_runeData.status < 2 && m_gameState.gameTime > 0) {
        m_runeData.activationStartRemainingTime = m_gameState.gameTime;
      }
      if (m_runeData.status <= 1) {
        m_runeData.activationStartRemainingTime = -1;
      }
      bool runeDataChanged = false;
      if (m_runeData.type != resolvedRuneType) {
        m_runeData.type = resolvedRuneType;
        runeDataChanged = true;
      }
      if (m_runeData.status != 3) {
        m_runeData.status = 3;
        runeDataChanged = true;
      }
      if (runeDataChanged) {
        notifyRuneStatusChanged();
      }

      //更新哪一方激活能量机关
      const RobotData *currentRobot = getCurrentRobot();
      const bool myIsRed =
          currentRobot ? (currentRobot->team == TeamColor::RED)
                       : (m_currentRobotId < 100);
      const bool allyRuneActive = myIsRed ? m_isRedRuneActive : m_isBlueRuneActive;

      if(myIsRed && !allyRuneActive){
        m_isRedRuneActive = true;
        emit redRuneStatusUpdated();
      }
      else if (!myIsRed && !allyRuneActive){
        m_isBlueRuneActive = true;
        emit blueRuneStatusUpdated();
      }

      qInfo() << "[Event] Rune activation received:"
              << "eventId=" << eventId
              << "param=" << param
              << "team=" << (myIsRed ? "RED" : "BLUE")
              << "runeType=" << (resolvedRuneType == 0 ? "small" : "large")
              << "parsed=" << ok;

      //发送系统消息（当前只能收到己方的）
      addSystemMessage(QStringLiteral("%1方激活了%2能量机关")
          .arg(myIsRed ? QStringLiteral("红") : QStringLiteral("蓝"),
               (resolvedRuneType == 0) ? QStringLiteral("小") : QStringLiteral("大")), "#60D8B7");
      emit runeActived(m_runeData.type,m_runeData.status);
      break;
  }
  case 5:
      addSystemMessage(QStringLiteral("己方重装累计造成伤害 %1").arg(param),
                       "#60D8B7");
      break;
  case 6:
      addSystemMessage(QStringLiteral("对方重装累计造成伤害 %1").arg(param),
                       "#d52424");
      break;
  case 7: {
      const QString p = param;
      const RobotData *currentRobot = getCurrentRobot();
      const bool myIsRed = currentRobot ? (currentRobot->team == TeamColor::RED) : true;
      bool enemyTeamKnown = false;
      bool enemyTeamIsRed = false;

      if (p.isEmpty()) {
          enemyTeamKnown = true;
          enemyTeamIsRed = !myIsRed;
      } else if (p.compare("RED", Qt::CaseInsensitive) == 0) {
          enemyTeamKnown = true;
          enemyTeamIsRed = true;
      } else if (p.compare("BLUE", Qt::CaseInsensitive) == 0) {
          enemyTeamKnown = true;
          enemyTeamIsRed = false;
      }

      if (enemyTeamKnown && enemyTeamIsRed != myIsRed) {
            }
      addSystemMessage(QStringLiteral("对方呼叫了空中支援"), "#d52424");
      break;
  }
  case 8:{
    // 对方空中支援被反制。
    // 这里透传协议 param，后续如需按不同反制类型/阶段切换音效，
    // 只改 UI 层映射表即可，不必再动协议分发逻辑。
    addSystemMessage(QStringLiteral("对方空中支援被反制"), "#17dd56");
    break;
  }
  case 9: {
      const QString normalizedParam =
          QString(param).replace(QStringLiteral("，"), QStringLiteral(","));
      const QStringList parts = normalizedParam.split(",");
      bool okTeam = false;
      bool okTarget = false;
      const int hitTeam = parts.value(0).trimmed().toInt(&okTeam);
      const int targetId = parts.value(1).trimmed().toInt(&okTarget);
      const bool isRedTeam = okTeam && hitTeam == 1;
      const bool isBlueTeam = okTeam && hitTeam == 2;

      if (isRedTeam) {
          ++m_redDartHits;
      } else if (isBlueTeam) {
          ++m_blueDartHits;
      }

      if ((isRedTeam || isBlueTeam) && okTarget) {
          qInfo() << "[Event] Dart hit received:"
                  << "eventId=" << eventId
                  << "param=" << param
                  << "normalizedParam=" << normalizedParam
                  << "team=" << (isRedTeam ? "RED" : "BLUE")
                  << "targetId=" << targetId
                  << "targetName=" << dartTargetName(targetId);
          const int teamDartHitCount =
              isRedTeam ? m_redDartHits : m_blueDartHits;
          setDartMessageData(isRedTeam, targetId, teamDartHitCount);
          emit dartMessageTriggered();
          addSystemMessage(
              QStringLiteral("%1方飞镖命中%2")
                  .arg(isRedTeam ? QStringLiteral("红") : QStringLiteral("蓝"),
                       dartTargetName(targetId)));
      } else {
          qWarning() << "[Event] Dart hit parse failed:"
                     << "eventId=" << eventId
                     << "param=" << param
                     << "normalizedParam=" << normalizedParam
                     << "parts=" << parts
                     << "okTeam=" << okTeam
                     << "hitTeam=" << hitTeam
                     << "okTarget=" << okTarget
                     << "targetId=" << targetId;
      }

      if (isRedTeam || isBlueTeam) {
          emitDataChanged();
      }
      break;
  }
  case 10: {
      // 仅在正式战斗阶段处理飞镖闸门事件，避免倒计时/准备阶段
      // 赛事引擎发送的初始化事件被误播为闸门开启音效。
      if (!isBattleStage(m_gameState.gameProgress)) {
          break;
      }
      const QString p = QString::fromStdString(data.param()).trimmed();
      const RobotData *currentRobot = getCurrentRobot();
      const bool myIsRed = currentRobot ? (currentRobot->team == TeamColor::RED) : true;
      bool openedTeamKnown = false;
      bool openedTeamIsRed = false;

      if (p.isEmpty()) {
          openedTeamKnown = true;
          openedTeamIsRed = !myIsRed;
      } else if (p.compare("RED", Qt::CaseInsensitive) == 0) {
          openedTeamKnown = true;
          openedTeamIsRed = true;
      } else if (p.compare("BLUE", Qt::CaseInsensitive) == 0) {
          openedTeamKnown = true;
          openedTeamIsRed = false;
      } else if (p == "1") {
          openedTeamKnown = true;
          openedTeamIsRed = myIsRed;
      } else if (p == "2") {
          openedTeamKnown = true;
          openedTeamIsRed = !myIsRed;
      }

      // 协议语义上 event 10 是"对方飞镖闸门开启"；
      // 但 web 模拟器为了便于测试，会显式传入 RED/BLUE，此时直接按传入队伍显示。
      if (openedTeamKnown) {
          qDebug() << "[DartDebug] dartGateOpened -> openedTeamIsRed:" << openedTeamIsRed;
          emit dartGateOpened(openedTeamIsRed, true);
      }
      addSystemMessage(QStringLiteral("对方飞镖闸门开启"), "#d52424");
      break;
  }
  case 11:
      {
          const RobotData *currentRobot = getCurrentRobot();
          const bool myIsRed =
              currentRobot ? (currentRobot->team == TeamColor::RED)
                           : (m_currentRobotId < 100);

          // 5000ms debounce: 语音时长约 2-3s，留足余量避免打断其它语音
          const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
          if (m_lastBaseUnderAttackEventMs <= 0 || nowMs - m_lastBaseUnderAttackEventMs >= 5000) {
            m_lastBaseUnderAttackEventMs = nowMs;
            emit baseUnderAttackEvent(myIsRed);
          }

          emit baseAttacked(myIsRed ? TeamColor::RED : TeamColor::BLUE);
          if (myIsRed) {
            emit redBaseAttackedChanged();
          } else {
            emit blueBaseAttackedChanged();
          }
          addSystemMessage(QStringLiteral("基地正在遭受攻击！")
             , "#d52424");
      }
      break;
  case 12:{
      if (const RobotData *currentRobot = getCurrentRobot()) {
          emit enemyOutpostStoppedEvent(currentRobot->team != TeamColor::RED);
      }
      addSystemMessage(QStringLiteral("对方前哨站停转")
          , "#60D8B7");//绿色
      break;
    }
  case 13:{
      if (const RobotData *currentRobot = getCurrentRobot()) {
          emit enemyBaseShieldOpenedEvent(currentRobot->team != TeamColor::RED);
      }
      addSystemMessage(QStringLiteral("对方基地护甲展开")
          , "#60D8B7");//绿色
      break;
    }
  case 14:
      break;
  case 15:
      break;
  default:
      break;
  }
}

int GameData::currentRuneType() const {
  return m_runeData.type;
}

void GameData::notifyRuneStatusChanged() {
  emit runeStatusDataChanged();
  emit runeStatusChanged(m_runeData);
}


void GameData::setDartMessageData(bool isRedTeam, int targetId,
                                  int teamDartHitCount) {
  QVariantMap result;
  result["isRedTeam"] = isRedTeam;
  result["targetId"] = targetId;
  result["targetName"] = dartTargetName(targetId);
  result["occlusionDurationSec"] =
      RM::Dart::dartOcclusionDurationSeconds(targetId, teamDartHitCount);
  m_dartMessageData = result;
  emit dartMessageDataChanged();
}

void GameData::simulateDartHit(int team, int targetId) {
  // 走完整 processProtocolData 路径，与 MQTT 赛事引擎 Event topic 完全一致
  robomaster::RoboMasterMessage wrapper;
  auto *event = wrapper.mutable_event();
  event->set_event_id(9);
  event->set_param(std::to_string(team) + "," + std::to_string(targetId));
  qInfo() << "[Simulator] Injecting dart hit via processProtocolData: team="
          << team << "targetId=" << targetId;
  processProtocolData(wrapper);
}

void GameData::simulateGameTimeElapse(int seconds) {
  if (seconds <= 0) return;
  // 走完整 updateGameStatus 路径，与 MQTT GameStatus topic 赛事引擎协议完全一致
  const int newTime =
      std::max(0, static_cast<int>(m_gameState.gameTime) - seconds);
  robomaster::GameStatus status;
  status.set_current_stage(
      static_cast<uint32_t>(static_cast<int>(m_gameState.gameProgress)));
  status.set_stage_countdown_sec(newTime);
  status.set_stage_elapsed_sec(
      static_cast<int32_t>(m_gameState.stageElapsed) + seconds);
  status.set_red_score(m_gameState.redScore);
  status.set_blue_score(m_gameState.blueScore);
  status.set_current_round(m_gameState.currentRound);
  status.set_total_rounds(1); // 模拟器默认单局
  status.set_is_paused(m_gameState.isPaused);
  qInfo() << "[Simulator] Game time elapse:"
          << m_gameState.gameTime << "->" << newTime
          << "( -" << seconds << "s )  via updateGameStatus (MQTT path)";
  updateGameStatus(status);
}



int GameData::activatedRuneArms() const {
  return m_runeData.activatedArms;
}

QVariantList GameData::runeGroupAverageRings() const {
  QMutexLocker locker(&m_mutex);
  QVariantList list;
  for (float v : m_runeData.groupAverageRings) list << v;
  return list;
}

QVariantList GameData::runeGroupDeltas() const {
  QMutexLocker locker(&m_mutex);
  QVariantList list;
  for (int v : m_runeData.groupDeltas) list << v;
  return list;
}

void GameData::updateGlobalUnitStatus(const robomaster::GlobalUnitStatus &data) {
  const bool isBluePerspective = m_currentRobotId >= 100;
  const TeamColor allyTeam =
      isBluePerspective ? TeamColor::BLUE : TeamColor::RED;
  const TeamColor enemyTeam =
      isBluePerspective ? TeamColor::RED : TeamColor::BLUE;
  const QList<int> compactAllyRoster =
      isBluePerspective ? QList<int>{101, 102, 103} : QList<int>{1, 2, 3};
  const QList<int> compactEnemyRoster =
      isBluePerspective ? QList<int>{1, 2, 3} : QList<int>{101, 102, 103};
  const QList<int> midAllyRoster =
      isBluePerspective ? QList<int>{101, 102, 103, 104, 107}
                        : QList<int>{1, 2, 3, 4, 7};
  const QList<int> midEnemyRoster =
      isBluePerspective ? QList<int>{1, 2, 3, 4, 7}
                        : QList<int>{101, 102, 103, 104, 107};
  const QList<int> extendedAllyRoster = isBluePerspective
                                            ? QList<int>{101, 102, 103, 104, 106, 107}
                                            : QList<int>{1, 2, 3, 4, 6, 7};
  const QList<int> extendedEnemyRoster = isBluePerspective
                                             ? QList<int>{1, 2, 3, 4, 6, 7}
                                             : QList<int>{101, 102, 103, 104, 106, 107};

  const bool useExtendedRoster =
      data.robot_health_size() == extendedAllyRoster.size() ||
      data.robot_health_size() >=
          (extendedAllyRoster.size() + extendedEnemyRoster.size());
  const bool useMidRoster =
      !useExtendedRoster &&
      (data.robot_health_size() == midAllyRoster.size() ||
       data.robot_health_size() >=
           (midAllyRoster.size() + midEnemyRoster.size()));
  const QList<int> allyRoster = useExtendedRoster
                                    ? extendedAllyRoster
                                    : (useMidRoster ? midAllyRoster
                                                    : compactAllyRoster);
  const QList<int> enemyRoster = useExtendedRoster
                                     ? extendedEnemyRoster
                                     : (useMidRoster ? midEnemyRoster
                                                     : compactEnemyRoster);
  const bool hasEnemySnapshot =
      data.robot_health_size() > allyRoster.size() ||
      data.enemy_base_health() > 0 || data.enemy_outpost_health() > 0 ||
      data.enemy_base_status() > 0 || data.enemy_outpost_status() > 0 ||
      data.total_damage_enemy() > 0;

  for (auto &robot : m_robots) {
    robot.hasTabGlobalSnapshot = false;
    robot.tabGlobalCurrentHP = 0;
  }

  updateBaseHP(allyTeam, static_cast<quint16>(data.base_health()));
  updateBaseStatus(allyTeam, static_cast<quint8>(data.base_status()));

  // 2027 新增：累计控制度（胜负判定第二顺位）。
  // 官方字段 total_CP_ally/enemy 是"己方/对方"视角，需按当前机器人颜色映射到红蓝。
  const quint32 allyCP = static_cast<quint32>(data.total_cp_ally());
  const quint32 enemyCP = static_cast<quint32>(data.total_cp_enemy());
  if (isBluePerspective) {
    m_gameState.blueControlPoint = allyCP;
    m_gameState.redControlPoint = enemyCP;
  } else {
    m_gameState.redControlPoint = allyCP;
    m_gameState.blueControlPoint = enemyCP;
  }

  // 协议字段 base_shield -> BaseData.virtualShield (proto3 默认 0)
  if (isBluePerspective) {
    m_blueBase.virtualShield = static_cast<quint16>(data.base_shield());
  } else {
    m_redBase.virtualShield = static_cast<quint16>(data.base_shield());
  }
  updateOutpostHP(allyTeam, static_cast<quint16>(data.outpost_health()));
  updateOutpostStatus(allyTeam, static_cast<quint8>(data.outpost_status()));

  // 2027：雷达区域封锁圈（0x020E，cm → m）
  if (data.fortify_radius() > 0) {
    m_fortifyX = data.fortify_center_x() / 100.0f;
    m_fortifyY = data.fortify_center_y() / 100.0f;
    m_fortifyRadius = data.fortify_radius() / 100.0f;
  } else {
    m_fortifyX = m_fortifyY = m_fortifyRadius = 0.0f;
  }

  // 2027：0x0101 带来的 4 个阵地控制状态（R前哨/B前哨/R基地/B基地）覆盖本地推算
  if (data.control_state_size() >= 4) {
    m_controlPointModel.applyServerStates(
        isBluePerspective ? 1 : 0,
        static_cast<int>(data.control_state(0)),
        static_cast<int>(data.control_state(1)),
        static_cast<int>(data.control_state(2)),
        static_cast<int>(data.control_state(3)));
  }

  if (hasEnemySnapshot) {
    updateBaseHP(enemyTeam, static_cast<quint16>(data.enemy_base_health()));
    updateBaseStatus(enemyTeam, static_cast<quint8>(data.enemy_base_status()));
    // 敌方虚拟护盾映射
    if (isBluePerspective) {
      m_redBase.virtualShield = static_cast<quint16>(data.enemy_base_shield());
    } else {
      m_blueBase.virtualShield = static_cast<quint16>(data.enemy_base_shield());
    }
    updateOutpostHP(enemyTeam,
                    static_cast<quint16>(data.enemy_outpost_health()));
    updateOutpostStatus(enemyTeam,
                        static_cast<quint8>(data.enemy_outpost_status()));
  }

  auto applyRobotSnapshot = [this, &data](int topicIndex, int robotId) -> int {
    if (topicIndex >= data.robot_health_size()) {
      return 0;
    }

    RobotData *robot = findRobotById(robotId);
    if (!robot) {
      return 0;
    }

    const quint16 globalHp =
        static_cast<quint16>(data.robot_health(topicIndex));
    const quint16 prevHP = robot->currentHP;
    const bool hasStaticConnection =
        robot->isClientConnected || robot->isControllerConnected;
    robot->tabGlobalCurrentHP = globalHp;
    robot->currentRoundMaxHP = qMax(robot->currentRoundMaxHP, globalHp);
    if (globalHp > 0 || !hasStaticConnection) {
      robot->currentHP = globalHp;
    }
    robot->lastUpdateTime = QDateTime::currentDateTime();
    robot->hasTabGlobalSnapshot = true;

    if (topicIndex < data.robot_bullets_size()) {
      const int bullets = std::max(0, data.robot_bullets(topicIndex));
      if (robotId == 1 || robotId == 101) {
        robot->allowedAmmo42mm = static_cast<quint16>(bullets);
      } else {
        robot->allowedAmmo17mm = static_cast<quint16>(bullets);
      }
    }

    if (globalHp == 0 && !hasStaticConnection &&
        robot->status != RobotStatus::OFFLINE) {
      robot->status = RobotStatus::DESTROYED;
    } else if (globalHp > 0 && robot->status == RobotStatus::DESTROYED) {
      robot->status = RobotStatus::NORMAL;
    }

    if (globalHp > 0 && robot->currentHP < prevHP && prevHP > 0) {
      robot->isOutOfCombat = false;
      robot->lastDamageTime = QDateTime::currentDateTime();
    }

    emit robotDataUpdated(static_cast<quint8>(robotId));
    return globalHp;
  };

  int allyTotalHp = 0;
  const int allyRobotCount =
      std::min(data.robot_health_size(), static_cast<int>(allyRoster.size()));
  for (int i = 0; i < allyRobotCount; ++i) {
    allyTotalHp += applyRobotSnapshot(i, allyRoster.at(i));
  }

  int enemyTotalHp = 0;
  for (int i = 0; hasEnemySnapshot && i < enemyRoster.size(); ++i) {
    enemyTotalHp += applyRobotSnapshot(i + allyRoster.size(), enemyRoster.at(i));
  }

  if (isBluePerspective) {
    m_blueRobotTotalHP = allyTotalHp;
    if (hasEnemySnapshot) {
      m_redRobotTotalHP = enemyTotalHp;
    }
    m_blueTeamStats.totalDamageDealt = data.total_damage_ally();
    if (hasEnemySnapshot || data.total_damage_enemy() > 0) {
      m_redTeamStats.totalDamageDealt = data.total_damage_enemy();
    }
  } else {
    m_redRobotTotalHP = allyTotalHp;
    if (hasEnemySnapshot) {
      m_blueRobotTotalHP = enemyTotalHp;
    }
    m_redTeamStats.totalDamageDealt = data.total_damage_ally();
    if (hasEnemySnapshot || data.total_damage_enemy() > 0) {
      m_blueTeamStats.totalDamageDealt = data.total_damage_enemy();
    }
  }

  emit myRobotUpdated();
  emitDataChanged();
  emit injuryStatsUpdated();
}

void GameData::processRobotRespawnStatusMap(const QVariantMap &status) {
  // 归一化网络侧的增量状态，并同时驱动统一弹窗状态机与 QML。
  qDebug() << "GameData: processRobotRespawnStatusMap ->" << status;
    // 采样日志：记录处理时间戳与关键字段，便于与 NetworkManager 链路比对
    qInfo() << "[RespawnDebug] GameData: processRobotRespawnStatusMap ts=" << QDateTime::currentMSecsSinceEpoch()
      << "is_pending=" << status.value("is_pending_respawn")
      << "cur=" << status.value("current_respawn_progress")
      << "total=" << status.value("total_respawn_progress");

  const QVariantMap normalized = normalizeRobotRespawnStatus(status);
  const bool isPending = normalized.value("is_pending_respawn", false).toBool();
  const uint32_t cur = normalized.value("current_respawn_progress", 0).toUInt();
  const uint32_t total = normalized.value("total_respawn_progress", 0).toUInt();

  // 启发式识别"金币立即复活"：
  // 上一帧待复活，本帧退出待复活，且当前进度未完成（cur < total）。
  if (m_lastPendingRespawn && !isPending && total > 0 && cur < total) {
    m_paidRespawnPowerBoostEndTime = QDateTime::currentDateTime().addSecs(4);
    emit myRobotUpdated();
  }

  m_lastRespawnStatus = normalized;
  m_lastPendingRespawn = isPending;
  m_lastRespawnProgress = cur;
  m_lastRespawnTotal = total;

  emit robotRespawnStatusUpdated(normalized);
}

const OutpostData &GameData::getOutpostByTeam(TeamColor team) const {
  if (team == TeamColor::RED) {
    return m_redOutpostData;
  } else {
    return m_blueOutpostData;
  }
}

//比赛状态协议的统一落点（重置逻辑在此函数中）
void GameData::applyOfficialGameStateSnapshot(GameStage stage,
                                             quint16 remainingTime,
                                             quint16 redScore,
                                             quint16 blueScore,
                                             quint8 currentRound,
                                             bool isPaused) {
  const GameStage previousStage = m_gameState.gameProgress;
  const quint8 previousRound = m_gameState.currentRound;
  const bool enteredBattle =
      previousStage != GameStage::BATTLE && stage == GameStage::BATTLE;
  const bool advancedRound =
      currentRound > 0 && m_gameState.currentRound < currentRound;
  const bool stageChanged = (m_gameState.gameProgress != stage);
  const bool timeChanged = (m_gameState.gameTime != remainingTime);
  const bool scoreChanged =
      (m_gameState.redScore != redScore || m_gameState.blueScore != blueScore);
  const bool pauseChanged = (m_gameState.isPaused != isPaused);
  const bool roundChanged =
      (currentRound > 0 && m_gameState.currentRound != currentRound);
  bool currentRobotRoundStatsReset = false;//标记当前机器人本回合是否被重置
  const bool shouldResetDartHits =
      enteredBattle || advancedRound || stage == GameStage::SETTLEMENT;

  //进入新回合
  if (currentRound > 0 && m_gameState.currentRound < currentRound) {
    m_gameState.lastRound = m_gameState.currentRound;
    // 结算阶段不重置战斗分数基线，避免结算时基线丢失导致无法判定胜负
    if (stage != GameStage::SETTLEMENT) {
      m_hasBattleScoreBaseline = false;
      m_battleScoreBaselineRound = 0;
    }

    //黄牌清零
    if (RobotData *robot = findRobotById(m_currentRobotId)) {
      robot->yellowCardCount = 0;
      currentRobotRoundStatsReset = true;
    }
    // 系统消息按回合重置，避免上一回合消息残留到下一回合
    if (!m_systemMessages.isEmpty()) {
      m_systemMessages.clear();
      emit systemMessagesChanged();
    }
    m_lastPeriodicRewardNotifyTime = -1;
    }

  if (shouldResetDartHits) {
    m_redDartHits = 0;
    m_blueDartHits = 0;
    qDebug() << "[DartDebug] applyOfficialGameStateSnapshot: reset dart hits"
             << "enteredBattle=" << enteredBattle
             << "advancedRound=" << advancedRound
             << "inSettlement=" << (stage == GameStage::SETTLEMENT)
             << "currentRound=" << currentRound
             << "previousStage=" << static_cast<int>(previousStage)
             << "newStage=" << static_cast<int>(stage);
  }

  if (roundChanged && stage != GameStage::SETTLEMENT) {
    for (auto &robot : m_robots) {
      robot.currentRoundMaxHP = 0;
    }
  }

  updateBattleScoreBaseline(previousStage, stage, redScore, blueScore,
                            currentRound);

  m_gameState.gameProgress = stage;
  m_gameState.gameTime = remainingTime;
  m_gameState.redScore = redScore;
  m_gameState.blueScore = blueScore;
  if (currentRound > 0) {
    m_gameState.currentRound = currentRound;
  }
  m_gameState.isPaused = isPaused;
  m_gameState.lastUpdateTime = QDateTime::currentDateTime();

  if (stage == GameStage::BATTLE) {
    if (enteredBattle || advancedRound) {
      const bool observedFullStart =
          previousStage == GameStage::COUNTDOWN || remainingTime >= 419;
      qInfo().noquote()
          << QStringLiteral(
                 "[RuneVoice] GameData initializing battle previousStage=%1 "
                 "stage=%2 remaining=%3 previousRound=%4 currentRound=%5 "
                 "enteredBattle=%6 advancedRound=%7 observedFullStart=%8")
                 .arg(static_cast<int>(previousStage))
                 .arg(static_cast<int>(stage))
                 .arg(remainingTime)
                 .arg(previousRound)
                 .arg(currentRound)
                 .arg(enteredBattle)
                 .arg(advancedRound)
                 .arg(observedFullStart);
      m_runeVoicePromptTracker.startBattle(remainingTime, observedFullStart);
    }
    emitRuneVoicePromptIfDue();
  } else {
    if (previousStage == GameStage::BATTLE) {
      qInfo().noquote()
          << QStringLiteral(
                 "[RuneVoice] GameData leaving battle previousStage=%1 "
                 "stage=%2 remaining=%3 previousRound=%4 currentRound=%5")
                 .arg(static_cast<int>(previousStage))
                 .arg(static_cast<int>(stage))
                 .arg(remainingTime)
                 .arg(static_cast<int>(previousRound))
                 .arg(static_cast<int>(currentRound));
    }
    m_runeVoicePromptTracker.reset(
        stage == GameStage::SETTLEMENT
            ? QStringLiteral("settlement")
            : QStringLiteral("non_battle_stage"));
  }

  // 根据阶段设置比赛开始/结束标记，保证本地计时路径可用
  switch (m_gameState.gameProgress) {
  case GameStage::NOT_STARTED:
    m_gameState.gameStarted = false;
    m_gameState.gameEnded = false;
    m_hasBattleScoreBaseline = false;
    m_battleScoreBaselineRound = 0;
    m_lastPeriodicRewardNotifyTime = -1;
      break;
  case GameStage::SETTLEMENT:
    m_gameState.gameStarted = false;
    m_gameState.gameEnded = true;
    break;
  default:
    m_gameState.gameStarted = true;
    m_gameState.gameEnded = false;
    break;
  }

  // 根据阶段与暂停状态驱动弹窗意图（仅在状态变化时触发，避免帧级重复提交）
  if (m_popupStateMachine && (stageChanged || pauseChanged)) {
    // 使用批量事务：对阶段类弹窗（Prep/Countdown/BattlePause）做互斥选择并一次性提交，避免 UI 看到中间态
    m_popupStateMachine->beginBatchUpdate();
    // 决策顺序：Paused(BattlePause) > COUNTDOWN > PREPARATION/SELF_CHECK (PrepPhase)
    if (m_gameState.isPaused) {
      // 统一由 BattlePausePopup 渲染暂停文案（技术暂停/战斗阶段暂停）
      m_popupStateMachine->submitIntent(Popup::PopupType::BattlePause,
                    Popup::PopupPriority::High,
                    Popup::PopupIntent::Show);
      m_popupStateMachine->submitIntent(Popup::PopupType::PrepPhase,
                                        Popup::PopupPriority::Normal,
                                        Popup::PopupIntent::Dismiss);
      m_popupStateMachine->submitIntent(Popup::PopupType::Countdown,
                                        Popup::PopupPriority::Normal,
                                        Popup::PopupIntent::Dismiss);
    } else if (m_gameState.gameProgress == GameStage::COUNTDOWN) {
      // 显示 Countdown，仅显示此类
      m_popupStateMachine->submitIntent(Popup::PopupType::Countdown,
                                        Popup::PopupPriority::Normal,
                                        Popup::PopupIntent::Show);
      // 其余阶段类隐藏
      m_popupStateMachine->submitIntent(Popup::PopupType::PrepPhase,
                                        Popup::PopupPriority::Normal,
                                        Popup::PopupIntent::Dismiss);
      m_popupStateMachine->submitIntent(Popup::PopupType::BattlePause,
                    Popup::PopupPriority::High,
                    Popup::PopupIntent::Dismiss);
    } else if (m_gameState.gameProgress == GameStage::PREPARATION ||
               m_gameState.gameProgress == GameStage::SELF_CHECK) {
      m_popupStateMachine->submitIntent(Popup::PopupType::PrepPhase,
                                        Popup::PopupPriority::Normal,
                                        Popup::PopupIntent::Show);
      m_popupStateMachine->submitIntent(Popup::PopupType::Countdown,
                                        Popup::PopupPriority::Normal,
                                        Popup::PopupIntent::Dismiss);
      m_popupStateMachine->submitIntent(Popup::PopupType::BattlePause,
                    Popup::PopupPriority::High,
                    Popup::PopupIntent::Dismiss);
    } else {
      // 非阶段弹窗时确保都关闭
      m_popupStateMachine->submitIntent(Popup::PopupType::PrepPhase,
                                        Popup::PopupPriority::Normal,
                                        Popup::PopupIntent::Dismiss);
      m_popupStateMachine->submitIntent(Popup::PopupType::Countdown,
                                        Popup::PopupPriority::Normal,
                                        Popup::PopupIntent::Dismiss);
      m_popupStateMachine->submitIntent(Popup::PopupType::BattlePause,
                    Popup::PopupPriority::High,
                    Popup::PopupIntent::Dismiss);
    }
    m_popupStateMachine->endBatchUpdate();
  }

  if (stageChanged) {
    emit gameStageChanged(stage);
  }
  if (timeChanged) {
    emit gameTimeUpdated(m_gameState.gameTime);
  }
  if (stageChanged || scoreChanged || pauseChanged || roundChanged) {
    emit gameStateUpdated();
  }
  if (currentRobotRoundStatsReset) {
    emit robotDataUpdated(m_currentRobotId);
    emit myRobotUpdated();
  }
  emitDataChanged();
}

void GameData::updateBattleScoreBaseline(GameStage previousStage,
                                         GameStage nextStage,
                                         quint16 redScore,
                                         quint16 blueScore,
                                         quint8 currentRound) {
  if (nextStage != GameStage::BATTLE) {
    return;
  }

  const quint8 normalizedRound = currentRound > 0 ? currentRound : m_gameState.currentRound;
  const bool enteringBattle = previousStage != GameStage::BATTLE;
  const bool roundChanged =
      m_hasBattleScoreBaseline && m_battleScoreBaselineRound != normalizedRound;
  if (m_hasBattleScoreBaseline && !enteringBattle && !roundChanged) {
    return;
  }

  m_hasBattleScoreBaseline = true;
  m_battleScoreBaselineRound = normalizedRound;
  m_battleScoreBaselineRed = redScore;
  m_battleScoreBaselineBlue = blueScore;
}

int GameData::roundScoreDelta(bool redSide) const {
  if (!m_hasBattleScoreBaseline) {
    return 0;
  }

  const int currentScore =
      redSide ? static_cast<int>(m_gameState.redScore)
              : static_cast<int>(m_gameState.blueScore);
  const int baselineScore =
      redSide ? static_cast<int>(m_battleScoreBaselineRed)
              : static_cast<int>(m_battleScoreBaselineBlue);
  return currentScore - baselineScore;
}

int GameData::redRoundScoreDelta() const {
  return roundScoreDelta(true);
}

int GameData::blueRoundScoreDelta() const {
  return roundScoreDelta(false);
}

void GameData::notifyPeriodicRewards(GameStage previousStage,
                                     int previousGameTime) {
  //定义"定时奖励检查点"结构：比赛剩余多少时间时，获得多少金币和空中支援时间
  struct PeriodicRewardCheckpoint {
    int timeRemaining;
    int goldReward;
  };

  // 按 RMUC 2027 规则手册表 5-6 设置：
  // 06:59 初始 800、05:59~01:59 每分钟 +100、00:59 +300。
  // 注意：这里只是本地系统消息提示，真实经济来自协议的 red_economy / blue_economy 字段。
  static constexpr PeriodicRewardCheckpoint kPeriodicRewardCheckpoints[] = {
      {419, 800}, {359, 100}, {299, 100}, {239, 100},
      {179, 100}, {119, 100}, {59, 300}};

  const GameStage currentStage = m_gameState.gameProgress;
  const int currentGameTime = m_gameState.gameTime;
  //判断当前是否属于刚进入比赛
  const bool enteredBattle =
      !isBattleStage(previousStage) && isBattleStage(currentStage);

  //当前不在比赛阶段，直接返回
  if (!isBattleStage(currentStage)) {
    return;
  }

  //并不是刚进入比赛，直接返回
  if (previousGameTime == currentGameTime && !enteredBattle) {
    return;
  }
  //遍历检查奖励点
  for (const auto &checkpoint : kPeriodicRewardCheckpoints) {
    const bool crossedCheckpoint =
        previousGameTime > checkpoint.timeRemaining &&
        currentGameTime <= checkpoint.timeRemaining;//是否跨越了奖励点
    const bool hitBattleEntryCheckpoint =
        enteredBattle && currentGameTime == checkpoint.timeRemaining;//特殊处理刚进入比赛阶段
    if (!crossedCheckpoint && !hitBattleEntryCheckpoint) {
      continue;
    }

    if (m_lastPeriodicRewardNotifyTime != checkpoint.timeRemaining) {
      addSystemMessage(QStringLiteral("获得%1金币")
                           .arg(checkpoint.goldReward),
                       QStringLiteral("#FFFFFF"));
      m_lastPeriodicRewardNotifyTime = checkpoint.timeRemaining;
    }
  }
}

/**
 * @brief 更新比赛状态
 * @param data Protobuf 格式的比赛信息消息
 */
void GameData::updateGameState(const robomaster::GameInfo &data) {
  const GameStage previousStage = m_gameState.gameProgress;
  const int previousGameTime = m_gameState.gameTime;  //更新前比赛剩余时间
  const bool economyChanged =
      (m_redEconomy != static_cast<int>(data.red_economy()) ||
       m_blueEconomy != static_cast<int>(data.blue_economy()));

  m_redEconomy = data.red_economy();
  m_blueEconomy = data.blue_economy();
  if (economyChanged) {
    emit economyUpdated();
    emit currentTeamEconomyChanged();
  }

  applyOfficialGameStateSnapshot(static_cast<GameStage>(data.stage()),
                                 static_cast<quint16>(data.time_remaining()),
                                 static_cast<quint16>(data.red_score()),
                                 static_cast<quint16>(data.blue_score()),
                                 static_cast<quint8>(data.current_round()),
                                 data.is_paused());
  notifyPeriodicRewards(previousStage, previousGameTime);
}
//MQTT GameStatus更新
void GameData::updateGameStatus(const robomaster::GameStatus &data){
    const GameStage previousStage = m_gameState.gameProgress;
    const int previousGameTime = m_gameState.gameTime;
    applyOfficialGameStateSnapshot(
        static_cast<GameStage>(data.current_stage()),
        static_cast<quint16>(data.stage_countdown_sec()),
        static_cast<quint16>(data.red_score()),
        static_cast<quint16>(data.blue_score()),
        static_cast<quint8>(data.current_round()),
        data.is_paused());
    notifyPeriodicRewards(previousStage, previousGameTime);
}

void GameData::updateGlobalLogisticsStatus(
    const robomaster::GlobalLogisticsStatus &data) {
  const bool isBluePerspective = getMyRobotId() >= 100;
  TeamLogisticsStatusData &logistics =
      isBluePerspective ? m_blueLogisticsStatus : m_redLogisticsStatus;

  const quint32 previousRemainingEconomy = logistics.remainingEconomy;
  const quint64 previousTotalEconomyObtained = logistics.totalEconomyObtained;
  const quint32 previousTechLevel = logistics.techLevel;
  const quint32 previousEncryptionLevel = logistics.encryptionLevel;

  logistics.remainingEconomy = data.remaining_economy();
  logistics.totalEconomyObtained = data.total_economy_obtained();
  logistics.techLevel = data.tech_level();
  logistics.encryptionLevel = data.encryption_level();

  const int remainingEconomy = static_cast<int>(logistics.remainingEconomy);
  const bool economyChanged = isBluePerspective
                                  ? (m_blueEconomy != remainingEconomy)
                                  : (m_redEconomy != remainingEconomy);
  if (isBluePerspective) {
    m_blueEconomy = remainingEconomy;
  } else {
    m_redEconomy = remainingEconomy;
  }
  if (economyChanged) {
    emit economyUpdated();
    emit currentTeamEconomyChanged();
  }

  if (previousRemainingEconomy != logistics.remainingEconomy ||
      previousTotalEconomyObtained != logistics.totalEconomyObtained ||
      previousTechLevel != logistics.techLevel ||
      previousEncryptionLevel != logistics.encryptionLevel) {
    emitDataChanged();
  }
}

void GameData::updateGlobalSpecialMechanism(
    const robomaster::GlobalSpecialMechanism &data) {
  const int previousAllyFortressOccupationSec = m_allyFortressOccupationSec;
  const int previousEnemyFortressOccupationSec = m_enemyFortressOccupationSec;
  int nextAllyFortressOccupationSec = 0;
  int nextEnemyFortressOccupationSec = 0;
  const int mechanismCount =
      data.mechanism_id_size() < data.mechanism_time_sec_size()
          ? data.mechanism_id_size()
          : data.mechanism_time_sec_size();

  for (int i = 0; i < mechanismCount; ++i) {
    const quint32 mechanismId = data.mechanism_id(i);
    const int mechanismSec =
        data.mechanism_time_sec(i) < 0 ? 0 : data.mechanism_time_sec(i);

    if (mechanismId == 1) {
      nextAllyFortressOccupationSec = mechanismSec;
    } else if (mechanismId == 2) {
      nextEnemyFortressOccupationSec = mechanismSec;
    }
  }

  if (previousAllyFortressOccupationSec == nextAllyFortressOccupationSec &&
      previousEnemyFortressOccupationSec == nextEnemyFortressOccupationSec) {
    return;
  }

  m_allyFortressOccupationSec = nextAllyFortressOccupationSec;
  m_enemyFortressOccupationSec = nextEnemyFortressOccupationSec;

  if (previousAllyFortressOccupationSec != 1 &&
      nextAllyFortressOccupationSec == 1) {
    emit allyFortressOccupationAlertTriggered();
  }

  emitDataChanged();
}

void GameData::updateGameStateFromS1(int stage, int remainingTime, int redScore, int blueScore, int round, bool isPaused)
{
  const GameStage previousStage = m_gameState.gameProgress;
  const int previousGameTime = m_gameState.gameTime;
  applyOfficialGameStateSnapshot(static_cast<GameStage>(stage),
                                 static_cast<quint16>(remainingTime),
                                 static_cast<quint16>(redScore),
                                 static_cast<quint16>(blueScore),
                                 static_cast<quint8>(round), isPaused);
  notifyPeriodicRewards(previousStage, previousGameTime);
}



void GameData::updateSiloStatusFromSync(int targetId, int open) {
  const int boundedTargetId = qBound(1, targetId, 5);
  const int boundedGateState = qBound(0, open, 2);
  const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
  // 无论状态是否变化，都刷新最近同步时间，避免在线状态被误判离线。
  m_lastSiloUpdateMs = nowMs;
  if (m_siloTargetId == boundedTargetId && m_siloGateState == boundedGateState) {
    // 值未变化也视为一次有效下行回执（用于结束前端"切换中"状态）。
    emit siloStatusChanged();
    return;
  }
  m_siloTargetId = boundedTargetId;
  m_siloGateState = boundedGateState;
  qDebug() << "[DartDebug] updateSiloStatusFromSync -> target:" << m_siloTargetId
           << "open=" << m_siloGateState;
  emit siloStatusChanged();
  emitDataChanged();
}

// QML 调用：选择下一个飞镖目标（本地切换/优先同步后端）
int GameData::selectNextSiloTarget() {
  QMutexLocker locker(&m_mutex);
  // 1..5 循环
  int next = m_siloTargetId;
  if (next < 1 || next > 5)
    next = 1;
  else
    next = (next % 5) + 1;

  // 不做本地状态写入，避免出现"本地先切过去、随后被服务器纠正"的抖动。
  // 由服务器下发 DartSelectTargetStatusSync 作为唯一真相源。
  qDebug() << "[DartDebug] selectNextSiloTarget request ->" << next;
  emit siloCommandRequested(next, false, false);
  return next;
}

// QML 调用：请求开启闸门（确认）
bool GameData::requestSiloOpen() {
  QMutexLocker locker(&m_mutex);
  if (!isSiloConnected()) {
    qWarning() << "[DartDebug] requestSiloOpen blocked: silo offline";
    return false;
  }
  int target = qBound(1, m_siloTargetId, 5);
  // open=true, launchConfirm=false 表示请求开启闸门（非触发发射）
  qDebug() << "[DartDebug] requestSiloOpen -> target:" << target;
  emit siloCommandRequested(target, true, false);
  return true;
}

// QML 调用：请求发射飞镖（发射确认）
bool GameData::requestSiloFire() {
  QMutexLocker locker(&m_mutex);
  if (!isSiloConnected()) {
    qWarning() << "[DartDebug] requestSiloFire blocked: silo offline";
    return false;
  }
  int target = qBound(1, m_siloTargetId, 5);
  // open=false, launchConfirm=true 表示发射动作
  qDebug() << "[DartDebug] requestSiloFire -> target:" << target;
  emit siloCommandRequested(target, false, true);
  return true;
}

bool GameData::siloOnline() const {
  return isSiloConnected();
}

void GameData::updateBuff(const robomaster::Buff &data) {
  // 获取对应机器人
  quint8 robotId = 0;
  const quint32 robotIdRaw = static_cast<quint32>(data.robot_id());
  if (robotIdRaw == 0) {
    robotId = m_currentRobotId;
  } else if (robotIdRaw <= 255) {
    robotId = static_cast<quint8>(robotIdRaw);
  } else {
    qDebug() << "Ignore buff with invalid robot id:" << robotIdRaw;
    return;
  }

  RobotData *robot = findRobotById(robotId);
  if (!robot) {
    return;
  }

  // 更新对应的 buff 数据
  const quint32 buffTypeRaw = static_cast<quint32>(data.buff_type());
  if (buffTypeRaw > 255) {
    qDebug() << "Ignore buff with invalid buff type:" << buffTypeRaw << "robot:" << robotId;
    return;
  }
  const quint8 buffType = static_cast<quint8>(buffTypeRaw);
  const int buffLevel = static_cast<int>(data.buff_level());
  const quint32 buffMaxTime = static_cast<quint32>(data.buff_max_time());
  const quint32 buffLeftTime = static_cast<quint32>(data.buff_left_time());

  RobotData::BuffTimedData *slot = timedBuffByType(robot, buffType);
  if (!slot) {
    qDebug() << "Ignore unknown buff type:" << buffType << "robot:" << robotId;
    return;
  }

  //更新对应机器人的增益
  slot->level = buffLevel;
  slot->maxTime = buffMaxTime;
  slot->leftTimeAtSync = buffLeftTime;
  robot->lastUpdateTime = QDateTime::currentDateTime();

  emit robotDataUpdated(robotId);
  if (robotId == m_currentRobotId) {
    emit myRobotUpdated();
  }
  emit buffPointUpdated();
  emitDataChanged();
}


void GameData::processGameResult(quint8 winner) {
  // GameStatus 是官方阶段真相源。GameResult 事件可能早于携带最终
  // 数据的结算快照到达，不能抢先把阶段改成 SETTLEMENT。
  m_gameState.gameEnded = true;
  m_gameState.lastUpdateTime = QDateTime::currentDateTime();

  if (m_gameState.gameProgress == GameStage::SETTLEMENT) {
    // 裁判系统下发的胜方（1=红, 2=蓝）优先；未给出时按 2027 规则本地判定。
    const quint8 finalWinner =
        (winner == 1 || winner == 2) ? winner : determineWinner();
    emit gameResultReceived(finalWinner);
  }

  // 同步触发界面更新信号
  emit gameStateUpdated();
  emitDataChanged();
}

// 2027 官方胜负判定顺序（规则手册 5.8 赛制及获胜条件）：
//   1. 一方基地被击毁时，基地剩余血量高的一方获胜
//   2. 时间耗尽且双方基地均未被击毁：累计控制度高的一方获胜
//   3. 控制度一致：全队攻击伤害高的一方获胜
//   4. 攻击伤害一致：全队总剩余血量高的一方获胜
//   5. 仍无法判定：平局
// 返回值：0=平局, 1=红方, 2=蓝方
quint8 GameData::determineWinner() const {
  // 第 1 顺位：基地被击毁（血量归零）时比较基地剩余血量。
  // 若双方同时被击毁且血量相同，后续 2~4 条的前提（双方基地均未被击毁）
  // 不成立，直接判平局。
  const bool redBaseDestroyed = m_redBase.currentHP == 0;
  const bool blueBaseDestroyed = m_blueBase.currentHP == 0;
  if (redBaseDestroyed || blueBaseDestroyed) {
    if (m_redBase.currentHP != m_blueBase.currentHP) {
      return m_redBase.currentHP > m_blueBase.currentHP ? 1 : 2;
    }
    return 0;
  }

  // 第 2 顺位：累计控制度（GlobalUnitStatus.total_CP_*）。
  if (m_gameState.redControlPoint != m_gameState.blueControlPoint) {
    return m_gameState.redControlPoint > m_gameState.blueControlPoint ? 1 : 2;
  }

  // 第 3 顺位：全队攻击伤害。
  const int redDamage = redTotalDamage();
  const int blueDamage = blueTotalDamage();
  if (redDamage != blueDamage) {
    return redDamage > blueDamage ? 1 : 2;
  }

  // 第 4 顺位：全队总剩余血量（机器人血量来自 GlobalUnitStatus）。
  if (m_redRobotTotalHP != m_blueRobotTotalHP) {
    return m_redRobotTotalHP > m_blueRobotTotalHP ? 1 : 2;
  }

  // 第 5 顺位：平局。
  return 0;
}

void GameData::updateRadarMarkData(const robomaster::RadarMarkData &data) {
    // 缓存旧状态用于比较
    bool wasActivatable = m_runeData.isActivatable;

    // 更新 RuneData
    m_runeData.isActivatable = data.energy_activatable();

    // 只有在状态真正改变时才发射信号
    if (m_runeData.isActivatable != wasActivatable) {
         // 检测上升沿: 不可激活 -> 可激活，此时可能需要推断类型
         if (m_runeData.isActivatable) {
             // 判断是大符还是小符
             // 小符状态: bit 3-4 (0=未激活, 1=已激活, 2=正在激活)
             // 类型沿用最近一次 EventData 快照；两类协议消息异步到达，可能短暂滞后一帧。
             quint8 smallRuneStatus = (m_eventData >> 3) & 0x03;

             // 若小符已激活(1)，则提示大符；否则提示小符
             m_runeData.type = (smallRuneStatus == 1) ? 1 : 0;
         }

         notifyRuneStatusChanged();
    }

    // 更新历史状态
    m_runeData.wasActivatable = m_runeData.isActivatable;

    // 雷达标记进度字段目前未纳入客户端状态投影。
}

void GameData::updateGroundRobotPosition(const robomaster::GroundRobotPosition &data) {
  // 收到真实位置包，关闭演示模式
  if (m_demoMode) setDemoMode(false);

  // 确定己方阵营
  const RobotData *myRobot = getCurrentRobot();
  if (!myRobot) return;
  TeamColor allyTeam = myRobot->team;

  // 己方 ID 基数 (Red: 1-7, Blue: 101-107)
  int baseId = (allyTeam == TeamColor::BLUE) ? 100 : 0;

  // 使用统一更新方法更新各兵种数据
  auto updateIfValid = [&](int id, float x, float y) {
    if (x == 0 && y == 0) return; // 0,0 视为未发送数据

    RobotData *robot = findRobotById(id);
    if (robot) {
        robot->posX = static_cast<float>(x);
        robot->posY = static_cast<float>(y) ;
        // 发出位置更新信号供小地图使用
        emit robotPositionUpdated(id, robot->posX, robot->posY, robot->angle, false);
    }
  };

  updateIfValid(baseId + 1, data.hero_x(), data.hero_y());
  updateIfValid(baseId + 2, data.engineer_x(), data.engineer_y());
  updateIfValid(baseId + 3, data.infantry_3_x(), data.infantry_3_y());
  updateIfValid(baseId + 4, data.infantry_4_x(), data.infantry_4_y());

  emitDataChanged();
}

void GameData::updateEnemyPositions(const robomaster::MapRobotData &data) {
  // 收到真实敌方位置包，关闭演示模式
  if (m_demoMode) setDemoMode(false);

  // 确定敌方阵营
  const RobotData *myRobot = getCurrentRobot();
  if (!myRobot) return;
  TeamColor enemyTeam = (myRobot->team == TeamColor::RED) ? TeamColor::BLUE : TeamColor::RED;

  // 敌方 ID 基数 (Red: 1-7, Blue: 101-107)
  int baseId = (enemyTeam == TeamColor::BLUE) ? 100 : 0;

  // 定义更新辅助 Lambda
  auto updateEnemy = [&](int id, uint32_t x, uint32_t y) {
    if (x == 0 && y == 0) return; // 0,0 视为未发送数据

    RobotData *robot = findRobotById(id);
    if (robot) {
        // 协议单位是 cm，转换为 m (GameData 统一使用 m)
        robot->posX = static_cast<float>(x) / 100.0f;
        robot->posY = static_cast<float>(y) / 100.0f;

        // 发出位置更新信号供小地图使用
        emit robotPositionUpdated(id, robot->posX, robot->posY, robot->angle, false);
    }
  };

  // 映射各兵种数据
  updateEnemy(baseId + 1, data.hero_x(), data.hero_y());
  updateEnemy(baseId + 2, data.engineer_x(), data.engineer_y());
  updateEnemy(baseId + 3, data.infantry_3_x(), data.infantry_3_y());
  updateEnemy(baseId + 4, data.infantry_4_x(), data.infantry_4_y());
  updateEnemy(baseId + 5, data.infantry_5_x(), data.infantry_5_y());
  updateEnemy(baseId + 7, data.sentry_x(), data.sentry_y());

  emitDataChanged();
}

void GameData::updateRuneStatusSync(const robomaster::RuneStatusSync &data) {
    // RuneStatusSync 协议反映的是当前机器人/己方队伍的能量机关状态
    // 我们主要用它来补充 0x0101 中缺失的细节（如已激活的灯臂数量）

    bool changed = false;
    const int previousStatus = m_runeData.status;
    const int incomingRuneStatus = static_cast<int>(data.rune_status());
    const bool hasValidRuneStatus =
        incomingRuneStatus >= 1 && incomingRuneStatus <= 3;

    if (hasValidRuneStatus &&
        incomingRuneStatus != m_lastRuneStatusSyncStatus) {
      const QString oldStatus =
          m_lastRuneStatusSyncStatus == 0
              ? QStringLiteral("unknown")
              : QString::number(m_lastRuneStatusSyncStatus);
      qInfo().noquote()
          << QStringLiteral(
                 "[RuneVoice] RuneStatusSync status changed old=%1 new=%2 "
                 "stage=%3 gameTime=%4")
                 .arg(oldStatus)
                 .arg(incomingRuneStatus)
                 .arg(static_cast<int>(m_gameState.gameProgress))
                 .arg(m_gameState.gameTime);
      m_lastRuneStatusSyncStatus = incomingRuneStatus;
    }

    // 更新状态 (1: 未激活, 2: 正在激活, 3: 已激活)
    // 注意：以 0x0101 (Event Data) 为主，这里仅作辅助更新或在缺失时补充
    if (hasValidRuneStatus && m_runeData.status != incomingRuneStatus) {
        m_runeData.status = incomingRuneStatus;
        changed = true;
    if (m_runeData.status >= 2 && previousStatus < 2 && m_gameState.gameTime > 0) {
      m_runeData.activationStartRemainingTime = m_gameState.gameTime;
    } else if (m_runeData.status <= 1) {
      m_runeData.activationStartRemainingTime = -1;
    }

        //更新入能量机关哪一方激活的状态(默认当前协议是己方激活)
        if(data.rune_status() == 3){
          //根据当前视角或数据包属性分配给红/蓝方
          const RobotData *currentRobot = getCurrentRobot();
          if (currentRobot) {
              if (currentRobot->team == TeamColor::RED) {
                      m_isRedRuneActive = true;
                      emit redRuneStatusUpdated();
              } else {
                      m_isBlueRuneActive = true;
                      emit blueRuneStatusUpdated();
                  }
              }
          }
    }

    m_runeVoicePromptTracker.updateRuneStatus(
        static_cast<int>(data.rune_status()));

    // 更新已激活灯臂数量 (0-5)
    if (m_runeData.activatedArms != (int)data.activated_arms()) {
        m_runeData.activatedArms = data.activated_arms();
        changed = true;
    }

    const float incomingAverageRings = data.average_rings();
    const float sanitizedAverageRings =
        sanitizeFiniteRuneAverage(incomingAverageRings);
    if (!std::isfinite(static_cast<double>(incomingAverageRings))) {
        qWarning() << "GameData: RuneStatusSync average_rings is not finite,"
                   << "resetting to 0"
                   << "value=" << incomingAverageRings;
    }

    if (!qFuzzyCompare(m_runeData.averageRings, sanitizedAverageRings)) {
        m_runeData.averageRings = sanitizedAverageRings;
        changed = true;
    }

    // 如果状态或进度有变化，通知 UI
    if (changed) {
        notifyRuneStatusChanged();
    }

    // RuneStatusSync 是持续同步包，只在真正进入"已激活"时才触发一次性激活提示，
    // 避免小地图/事件提示被周期性同步反复续时，表现为一直显示。
    if (m_runeData.status == 3 && previousStatus != 3) {
        emit runeActived(m_runeData.type, m_runeData.status);
    }
}

void GameData::emitRuneVoicePromptIfDue() {
  const std::optional<RM::RuneVoicePrompt> prompt =
      m_runeVoicePromptTracker.updateTime(m_gameState.gameTime);
  if (!prompt.has_value()) {
    return;
  }

  qInfo().noquote()
      << QStringLiteral(
             "[RuneVoice] GameData prompt signal type=%1 chances=%2 file=%3 "
             "stage=%4 gameTime=%5")
             .arg(prompt->type == RM::RuneVoiceType::Small
                      ? QStringLiteral("small")
                      : QStringLiteral("large"))
             .arg(prompt->remainingChances)
             .arg(prompt->soundFileName)
             .arg(static_cast<int>(m_gameState.gameProgress))
             .arg(m_gameState.gameTime);
  emit runeVoicePromptRequested(static_cast<int>(prompt->type),
                                prompt->remainingChances);
}

void GameData::updateTechCoreMotionStateSync(
    const robomaster::TechCoreMotionStateSync &data) {
  qInfo() << "GameData: TechCoreMotionStateSync"
          << "maxLevel=" << data.maximum_difficulty_level()
          << "basicState=" << data.basic_state()
          << "putinState=" << data.putin_state()
          << "moveState=" << data.move_state()
          << "rotateState=" << data.rotate_state()
          << "enemyStatus=" << data.enemy_core_status()
          << "remainAll=" << data.remain_time_all()
          << "remainStep=" << data.remain_time_step();
  m_techCoreMotionState.maximumDifficultyLevel =
      data.maximum_difficulty_level();
  m_techCoreMotionState.basicState = data.basic_state();
  m_techCoreMotionState.putinState = data.putin_state();
  m_techCoreMotionState.moveState = data.move_state();
  m_techCoreMotionState.rotateState = data.rotate_state();
  m_techCoreMotionState.enemyCoreStatus = data.enemy_core_status();
  m_techCoreMotionState.remainTimeAll = data.remain_time_all();
  m_techCoreMotionState.remainTimeStep = data.remain_time_step();
  emit techCoreMotionStateSyncUpdated();
  emitDataChanged();
}

void GameData::updateSentryStatus(const SentryStatusData &data) {
  // 该兼容入口暂未映射字段；哨兵状态目前由统一机器人状态链路更新。
}

/**
 * @brief 处理协议数据
 * @details 根据消息类型分发到相应的更新函数。
 * @param message 接收到的 Protobuf 消息
 */
void GameData::processProtocolData(
    const robomaster::RoboMasterMessage &message) {
  switch (message.payload_case()) {
  case robomaster::RoboMasterMessage::PAYLOAD_NOT_SET:
    // 忽略空 payload，避免高频日志刷屏导致性能问题
    break;
  case robomaster::RoboMasterMessage::kRobotStatus:
    updateRobotData(message.robot_status());
    break;
  case robomaster::RoboMasterMessage::kGameInfo:
    updateGameState(message.game_info());
    // 0x020D: 雷达标记数据/哨兵与能量机关信息
    if (message.game_info().has_radar_mark_data()) {
        const auto &radar = message.game_info().radar_mark_data();
        updateRadarMarkData(radar);
    }
    break;
  case robomaster::RoboMasterMessage::kMapClick:
    // 处理地图点击
    break;
  case robomaster::RoboMasterMessage::kGuardCtrl:
    // 处理哨兵控制
    break;
  case robomaster::RoboMasterMessage::kDartCmd:
    // 处理飞镖指令
    qDebug() << "[DartDebug] processProtocolData: received kDartCmd";
    // 当前仅记录收到指令，字段尚未映射到状态中心。
    break;
  case robomaster::RoboMasterMessage::kBattleMsg:
    // 处理战场消息 (旧逻辑保留，如果还有其他BattleMessage来源)
    if (message.has_battle_msg()) {
      const auto &msg = message.battle_msg();
      QString content = QString::fromStdString(msg.content());
      emit battleMessageReceived(content, msg.duration(), msg.color_hex());
    }
    break;
  case robomaster::RoboMasterMessage::kRefereeWarning:
    // 处理统一的裁判警告消息
    if (message.has_referee_warning()) {
        updateRefereeWarning(message.referee_warning());
    }
    break;
  case robomaster::RoboMasterMessage::kPenaltyInfo:
    if (message.has_penalty_info()) {
      updatePenalty(message.penalty_info());
    }
    break;
  case robomaster::RoboMasterMessage::kEnemyPositions:
    updateEnemyPositions(message.enemy_positions());
    break;
  case robomaster::RoboMasterMessage::kGroundRobotPosition:
    updateGroundRobotPosition(message.ground_robot_position());
    break;
  case robomaster::RoboMasterMessage::kVideoCtrl:
    updateVideoControl(message.video_ctrl());
    break;
  case robomaster::RoboMasterMessage::kGlobalUnitStatus:
    updateGlobalUnitStatus(message.global_unit_status());
    break;
  case robomaster::RoboMasterMessage::kInternalStatus:
    updateGlobalUnitStatusInternal(message.internal_status());
    break;
  case robomaster::RoboMasterMessage::kEvent: {
    const auto &evt = message.event();
    const int eventId = evt.event_id();
    const QString param = QString::fromStdString(evt.param()).trimmed();

    if (eventId == 0x0101) {
      bool ok = false;
      const quint32 eventData = param.toUInt(&ok);
       if (ok) {
        const quint8 dartTarget = (eventData >> 20) & 0x07;
        const quint8 prevDartTarget = (m_eventData >> 20) & 0x07;

        if (dartTarget != prevDartTarget && dartTarget != 0) {
          const RobotData *currentRobot = getCurrentRobot();
          const bool myIsRed =
              currentRobot ? (currentRobot->team == TeamColor::RED)
                           : (m_currentRobotId < 100);
          const bool enemyIsRed = !myIsRed;

          setDartMessageData(enemyIsRed, dartTarget,
                             enemyIsRed ? m_redDartHits : m_blueDartHits);
          emit dartMessageTriggered();
          emit systemMessageReceived(
              QString("对方飞镖击中己方%1").arg(dartTargetName(dartTarget)));
        }

        const quint8 smallRune = (eventData >> 3) & 0x03;
        const quint8 bigRune = (eventData >> 5) & 0x03;

        int newStatus = 1;
        int newType = m_runeData.type;
        if (bigRune == 2) {
          newStatus = 2;
          newType = 1;
        } else if (bigRune == 1) {
          newStatus = 3;
          newType = 1;
        } else if (smallRune == 2) {
          newStatus = 2;
          newType = 0;
        } else if (smallRune == 1) {
          newStatus = 3;
          newType = 0;
        }

        const int previousStatus = m_runeData.status;
        if (m_runeData.status != newStatus || m_runeData.type != newType) {
          m_runeData.status = newStatus;
          m_runeData.type = newType;
          if (newStatus >= 2 && previousStatus < 2 &&
              m_gameState.gameTime > 0) {
            m_runeData.activationStartRemainingTime = m_gameState.gameTime;
          } else if (newStatus <= 1) {
            m_runeData.activationStartRemainingTime = -1;
          }
          notifyRuneStatusChanged();
        }


        const quint8 outpostBuff = (eventData >> 27) & 0x03;
        const quint8 prevOutpostBuff = (m_eventData >> 27) & 0x03;
        if (outpostBuff != prevOutpostBuff && outpostBuff == 1) {
          emit systemMessageReceived("己方前哨站增益已激活");
        }

        m_eventData = eventData;
      }
    } else if (eventId == 1) {
      eventInfo(evt);
    } else if (eventId == 2) {
      eventInfo(evt);
    } else if (eventId == 3) {

      const QStringList parts = param.split(",");
      if (parts.size() >= 2) {
        const int previousStatus = m_runeData.status;
        m_runeData.type = 1;
        m_runeData.status = std::max(m_runeData.status, 3);
        if (m_runeData.status >= 2 && previousStatus < 2 &&
            m_gameState.gameTime > 0) {
          m_runeData.activationStartRemainingTime = m_gameState.gameTime;
        }
        const int activatedArms = parts[0].toInt();
        const float averageRings = parts[1].toFloat();
        m_runeData.activatedArms = activatedArms;
        m_runeData.averageRings = averageRings;
        notifyRuneStatusChanged();

        addSystemMessage(
            QStringLiteral("大能量机关激活成功，点亮%1个灯臂，平均环数%2")
                .arg(activatedArms)
                .arg(QString::number(averageRings, 'f', 1)),
            QStringLiteral("#FFFFFF"));
      }

    } else if (eventId == 4) {
      eventInfo(evt);
      bool ok = false;
      const int protocolRuneType = param.toInt(&ok);
      const int resolvedRuneType =
          ok ? ((protocolRuneType == 2) ? 1 : 0) : currentRuneType();

      bool runeDataChanged = false;
      if (m_runeData.type != resolvedRuneType) {
        m_runeData.type = resolvedRuneType;
        runeDataChanged = true;
      }
      //强制转激活
      if (m_runeData.status != 3) {
        m_runeData.status = 3;
        runeDataChanged = true;
      }
      if (m_runeData.status >= 2 && m_gameState.gameTime > 0) {
        m_runeData.activationStartRemainingTime = m_gameState.gameTime;
      }
      if (runeDataChanged) {
        notifyRuneStatusChanged();
      }

      const RobotData *currentRobot = getCurrentRobot();
      const bool myIsRed =
          currentRobot ? (currentRobot->team == TeamColor::RED)
                       : (m_currentRobotId < 100);
      if (myIsRed) {
        m_isRedRuneActive = true;
        emit redRuneStatusUpdated();
      } else {
        m_isBlueRuneActive = true;
        emit blueRuneStatusUpdated();
      }
      emit runeActived(m_runeData.type, m_runeData.status);
    } else if (eventId == 5) {
      addSystemMessage(QStringLiteral("己方重装累计造成伤害 %1").arg(param),
                       QStringLiteral("#60D8B7"));
    } else if (eventId == 6) {
      addSystemMessage(QStringLiteral("对方重装累计造成伤害 %1").arg(param),
                       QStringLiteral("#d52424"));
    } else if (eventId == 7) {
      eventInfo(evt);
    } else if (eventId == 8) {
      eventInfo(evt);
    } else if (eventId == 9) {
      eventInfo(evt);
    } else if (eventId == 10) {
      eventInfo(evt);
    } else if (eventId == 11) {
      eventInfo(evt);
    } else if (eventId == 12) {
      eventInfo(evt);
    } else if (eventId == 13) {
      eventInfo(evt);
    } else if (eventId == 14 || eventId == 15) {
      // V1.3.0: 14=飞镖命中，15=双方飞镖闸门开启。
      // 两者均不是工程装配结果，不得修改 TechCore 状态。
      eventInfo(evt);
    } else if (eventId == 100) {
      emit systemMessageReceived(param);
    } else if (eventId == 2000) {
      bool ok = false;
      const int winner = param.toInt(&ok);
      if (ok) {
        processGameResult(static_cast<quint8>(winner));
      }
    } else if (eventId == 3001) {
      setKickedAll(true);
    } else if (eventId == 3002) {
      setKickedAll(false);
    }

    const QString officialPopupMessage = officialEventPopupMessageForEvent(
        evt, getCurrentRobot(), currentRuneType());
    if (!officialPopupMessage.isEmpty()) {
      emit officialEventPopupRequested(eventId, officialPopupMessage);
    }
    break;
  }
  case robomaster::RoboMasterMessage::kBaseHealth: {
    const auto &bh = message.base_health();
    // 协议使用 1=红方、2=蓝方；内部枚举使用 0=红方、1=蓝方。
    TeamColor team = (bh.team() == 1) ? TeamColor::RED : TeamColor::BLUE;

    updateBaseHP(team, bh.hp());

    // 旧协议只有无敌布尔值，对应到新状态码的 0（无敌）和 1（可攻击）。
    updateBaseStatus(team, bh.is_invincible() ? 0 : 1);
  } break;
  case robomaster::RoboMasterMessage::kRobotInjury: {
    updateRobotInjury(message.robot_injury());
  } break;
  case robomaster::RoboMasterMessage::kRobotModuleStatus: {
    updateRobotModuleStatus(message.robot_module_status());
  } break;
  case robomaster::RoboMasterMessage::kRobotRespawnStatus: {
    // 将 protobuf 字段转换为 QVariantMap 并转发
    const auto &r = message.robot_respawn_status();
    QVariantMap map;
    map["is_pending_respawn"] = r.is_pending_respawn();
    map["total_respawn_progress"] = static_cast<uint32_t>(r.total_respawn_progress());
    map["current_respawn_progress"] = static_cast<uint32_t>(r.current_respawn_progress());
    map["can_free_respawn"] = r.can_free_respawn();
    map["gold_cost_for_respawn"] = static_cast<uint32_t>(r.gold_cost_for_respawn());
    map["can_pay_for_respawn"] = r.can_pay_for_respawn();
    processRobotRespawnStatusMap(map);
  } break;
  case robomaster::RoboMasterMessage::kTechCoreMotionStateSync: {
    updateTechCoreMotionStateSync(message.tech_core_motion_state_sync());
  } break;
  case robomaster::RoboMasterMessage::kBuff: {
    updateBuff(message.buff());
  } break;
  case robomaster::RoboMasterMessage::kRobotPathPlanInfo: {
    updateSentryPath(message.robot_path_plan_info());
  } break;
  default:
    qDebug() << "Unknown message type:" << message.payload_case();
    break;
  }
}

void GameData::updateVideoControl(const robomaster::VideoControl &data) {
  emit videoSourceChanged(QString::fromStdString(data.video_url()),
                          data.is_playing());
}

void GameData::updateRobotPosition(const robomaster::RobotPosition &data) {
  // 收到真实位置包，关闭演示模式，避免模拟轨迹覆盖真实数据
  if (m_demoMode) setDemoMode(false);

  // 1.查找对应的机器人并更新内部 m_robots 管理的数据（默认当前机器人）
  RobotData *robot = findRobotById(data.robot_id());
  if (robot) {
    robot->posX = data.x();
    robot->posY = data.y();
    robot->angle = data.yaw();
    // RobotPosition 不携带高亮态；收到该包时清掉旧的雷达高亮，避免地图残留旧标记。
    robot->isHighLight = 0;
    robot->lastUpdateTime = QDateTime::currentDateTime();

    // 2. 发出完整信号，确保 UI（小地图）获得 ID 和 高亮状态
    emit robotPositionUpdated(robot->robotId, robot->posX, robot->posY, robot->angle,
                              false);
  }
}

// 更新雷达发送位置信息
void GameData::updateRadarInfo(const robomaster::RadarInfoToClient &data) {
  // 雷达位置同样是真实数据源，关闭演示模式
  if (m_demoMode) setDemoMode(false);

  //获取己方阵营和敌方阵营
  const RobotData *currentRobot = getCurrentRobot();
  const TeamColor myTeam =
      currentRobot ? currentRobot->team
                   : ((m_currentRobotId >= 100) ? TeamColor::BLUE
                                               : TeamColor::RED);
  const TeamColor enemyTeam =
      (myTeam == TeamColor::RED) ? TeamColor::BLUE : TeamColor::RED;
  const QDateTime now = QDateTime::currentDateTime();

  //构造12个机器人的ID
  QList<quint8> orderedRobotIds;
  orderedRobotIds.reserve(12);
  for (quint8 baseId : kRadarRobotBaseIds) {
    orderedRobotIds.append(teamRobotId(baseId, enemyTeam));
  }
  for (quint8 baseId : kRadarRobotBaseIds) {
    orderedRobotIds.append(teamRobotId(baseId, myTeam));
  }

  //检查数据量是否正常
  const int packetCount = data.robot_info_size();
  const int expectedRobotCount = static_cast<int>(orderedRobotIds.size());
  const int robotCount = qMin(packetCount, expectedRobotCount);
  if (packetCount != expectedRobotCount) {
    qWarning() << "RadarInfoToClient count mismatch, expected"
               << expectedRobotCount << "got" << packetCount;
  }

  //更新每个机器人的坐标
  for (int i = 0; i < robotCount; ++i) {
    RobotData *robot = findRobotById(orderedRobotIds.at(i));
    if (!robot) {
      continue;
    }

    const auto &info = data.robot_info(i);
    robot->posX = static_cast<float>(info.target_pos_x()) / 100.0f;
    robot->posY = static_cast<float>(info.target_pos_y()) / 100.0f;
    robot->isHighLight = static_cast<quint8>(info.is_high_light());
    robot->lastUpdateTime = now;

    emit robotPositionUpdated(robot->robotId, robot->posX, robot->posY,
                              robot->angle, robot->isHighLight);
  }

  emitDataChanged();
}




// === 机器人伤害更新 ===
void GameData::updateRobotInjury(const robomaster::RobotInjuryStat &data) {
  // 将 RobotInjuryStat 映射到 ~ 面板的五类统计
  m_injuryTotal = data.total_damage();
  m_injuryCollision = data.collision_damage();
  m_injury17mm = data.small_projectile_damage();
  m_injury42mm = data.large_projectile_damage();
  // 官方 1.2 中模块离线扣血与异常离线扣血分字段上报，这里统一汇总到离线类目。
  m_injuryOffline = data.module_offline_damage() + data.offline_damage();
  // 警告：penalty + server_kill + dart_splash
  m_injuryWarning = data.penalty_damage() + data.server_kill_damage() + data.dart_splash_damage();

  emit injuryStatsUpdated();
  emitDataChanged();
}

// === 模块在线状态更新（RobotModuleStatus）MQTT协议处理 ===
void GameData::updateRobotModuleStatus(const robomaster::RobotModuleStatus &data) {
  // 1. 更新结构化 Map，供 DamagePanel 和 LeftBottomPanel 精确引用
  m_robotModuleStatusMap["power_manager"] = data.power_manager();
  m_robotModuleStatusMap["rfid"] = data.rfid();
  m_robotModuleStatusMap["light_strip"] = data.light_strip();
  m_robotModuleStatusMap["small_shooter"] = data.small_shooter();
  m_robotModuleStatusMap["big_shooter"] = data.big_shooter();
  m_robotModuleStatusMap["uwb"] = data.uwb();
  m_robotModuleStatusMap["armor"] = data.armor();
  m_robotModuleStatusMap["video_transmission"] = data.video_transmission();
  m_robotModuleStatusMap["capacitor"] = data.capacitor();
  m_robotModuleStatusMap["main_controller"] = data.main_controller();

  //获取当前机器人类型（是否是重装）
  const RobotData *currentRobot = getCurrentRobot();
  const bool isHero = currentRobot ? (currentRobot->robotId % 100 == 1) : false;

  // 2. 同时维护旧的列表结构，兼容已有的 Repeater 显示
  m_moduleStatus.clear();
  auto addModule = [&](const QString &name, uint32_t online,
                       bool notifyOfflineTransition = true) {
    const bool isOnline = (online == 1);//模块是否在线

    if (notifyOfflineTransition) {
      const auto previousState = m_lastModuleOnlineStates.constFind(name);//前一次状态
      const bool firstSeen = previousState == m_lastModuleOnlineStates.constEnd();//是否是第一次出现
      const bool becameOffline = !firstSeen && previousState.value() && !isOnline;
      if ((firstSeen && !isOnline) || becameOffline) {
        addSystemMessage(QStringLiteral("机器人%1模块离线").arg(name),
                         QStringLiteral("#d52424"));
      }
      m_lastModuleOnlineStates.insert(name, isOnline);
    }

    ModuleStatusData m{};
    QByteArray nameUtf8 = name.toUtf8();
    strncpy(m.moduleName, nameUtf8.constData(), sizeof(m.moduleName) - 1);
    m.moduleName[sizeof(m.moduleName) - 1] = '\0';
    m.isOnline = isOnline;
    m_moduleStatus.append(m);
  };

  // 装甲四块使用同一个在线值（来自 data.armor）
  addModule("装甲0", data.armor());
  addModule("装甲1", data.armor());
  addModule("装甲2", data.armor());
  addModule("装甲3", data.armor());
  // 17mm测速（来自 small_shooter）(用发射机构状态)
  //如果是重装，则绑定42mm
  if (isHero) {
    addModule("42mm测速", data.big_shooter());
  }
  else{
    addModule("17mm测速", data.small_shooter());
  }
  // 图传（来自 video_transmission）
  addModule("图传", data.video_transmission());
  // RFID（来自 rfid）
  addModule("RFID", data.rfid());
  // UWB（来自 uwb）
  addModule("UWB", data.uwb());
  // WIFI 暂无真实上报，这里仅用于 UI 占位，不参与离线系统消息。
  addModule("WIFI", 0, false);
  // 灯条仅显示一个：灯条0（来自 light_strip）
  addModule("灯条0", data.light_strip());
  // 电容（来自 capacitor）
  addModule("电容", data.capacitor());

  emit moduleListChanged();
  emitDataChanged();
}

void GameData::recordDamageEvent(const DamageEventData &data) {
  DamageRecord record;
  record.attackerId = data.attackerId;
  record.victimId = data.victimId;
  record.damage = data.damage;
  record.armorId = data.armorId;
  record.hurtType = data.hurtType;
  record.timestamp = QDateTime::currentDateTime();

  m_damageHistory.append(record);

  // 更新伤害统计
  updateDamageStats();

  // 机器人的 HP 和 Status 完全由 updateStandardStatus 权威数据驱动。
  RobotData *victim = findRobotById(data.victimId);
  if (victim) {
      // 仅发送信号通知 UI 刷新（例如显示受击特效），但不修改核心状态
      emit robotDataUpdated(data.victimId);
  }
}

// 辅助函数：获取机器人名称
static QString getRobotName(int robotId) {
    int id = (robotId > 100) ? (robotId - 100) : robotId;
    switch (id) {
        // RM2027：1=重装、2=保留位（无机器人，不显示）、6=空中系统
        case 1: return "重装";
        case 2: return "";
        case 3: return "步兵3";
        case 4: return "步兵4";
        case 5: return "步兵5";
        case 6: return "空中系统";
        case 7: return "哨兵";
        case 8: return "飞镖";
        case 9: return "雷达";
        default: return QString("未知(%1)").arg(id);
    }
}

// 辅助函数：获取机器人颜色
static QString getRobotColor(int robotId) {
    // 假设 1-100 为红方，101+ 为蓝方
    if (robotId <= 100) {
        return "#FF5050"; // 红方颜色
    } else {
        return "#50A0FF"; // 蓝方颜色
    }
}

void GameData::recordKill(quint8 killerId, quint8 victimId) {
    // 记录击杀事件
    RobotData *killer = findRobotById(killerId);
    RobotData *victim = findRobotById(victimId);

    if (victim) {
        bool isFirstBlood = false;
        int currentKillStreak = 1;

        if (killerId != 0 && killer) {
            // 首杀判定。
            if (m_totalKills == 0) {
                isFirstBlood = true;
            }
            m_totalKills++;

            // 连杀判定 (双杀/三杀等通常要求在一定时间内完成，如 10s 内)
            QDateTime now = QDateTime::currentDateTime();
            if (m_lastKillTimes.contains(killerId)) {
                QDateTime lastKillTime = m_lastKillTimes[killerId];
                if (lastKillTime.secsTo(now) <= 10) { // 10秒内连杀
                    m_killStreaks[killerId]++;
                } else {
                    m_killStreaks[killerId] = 1;
                }
            } else {
                m_killStreaks[killerId] = 1;
            }
            m_lastKillTimes[killerId] = now;
            currentKillStreak = m_killStreaks[killerId];
        }

        // 记录击杀信息
        KillRecord record(killerId, victimId, currentKillStreak, isFirstBlood);
        m_killRecords.append(record);

        emit robotDataUpdated(killerId);
        emit robotDataUpdated(victimId);

        // 发送信号，包含完整击杀记录
        emit killEventOccurred(record);
        emitDataChanged();
    }
}

// MQTT PenaltyInfo 默认为当前机器人判罚信息。
void GameData::updatePenalty(const robomaster::PenaltyInfo &data) {
  //超功率
  if (data.penalty_type() == 4) {
    if (RobotData *robot = findRobotById(m_currentRobotId)) {
      const quint32 effectSec = data.penalty_effect_sec();
      robot->chassisOverPowerCutSeconds =
          static_cast<quint16>(qMin<quint32>(effectSec, 65535u));
      emit robotDataUpdated(m_currentRobotId);
      emit myRobotUpdated();
    }
  }

  //黄牌
  robomaster::RefereeWarningData warning;
  warning.set_level(data.penalty_type());
  warning.set_offending_robot_id(m_currentRobotId);
  warning.set_penalty_effect_sec(data.penalty_effect_sec());
  warning.set_total_penalty_num(data.total_penalty_num());
  warning.set_source("MQTT");
  warning.set_timestamp(QDateTime::currentMSecsSinceEpoch());

  updateRefereeWarning(warning);
}

//哨兵路径规划更新
void GameData::updateSentryPath(const robomaster::RobotPathPlanInfo &data) {
  //归一化处理（可更改场地信息）
  constexpr float kMapWidthDm = 280.0f;
  constexpr float kMapHeightDm = 150.0f;

  auto normalizeCoord = [](qreal value, qreal maxMeters) -> qreal {
    qreal normalized = value;
    // 兼容两种输入：已经是归一化(0~1) 或 以分米为单位(0~地图尺寸)
    if (normalized > 1.0 || normalized < 0.0) {
      normalized = (maxMeters > 0.0) ? (normalized / maxMeters) : 0.0;
    }
    if (normalized < 0.0)
      normalized = 0.0;
    if (normalized > 1.0)
      normalized = 1.0;
    return normalized;
  };


  m_allySentryPath.startX =
      normalizeCoord(static_cast<float>(data.start_pos_x()), kMapWidthDm);
  m_allySentryPath.startY =
      normalizeCoord(static_cast<float>(data.start_pos_y()), kMapHeightDm);

  m_allySentryPath.pathDeltasX.clear();
  for (int i = 0; i < data.offset_x_size(); ++i) {
    m_allySentryPath.pathDeltasX.append(
      normalizeCoord(static_cast<float>(data.offset_x(i)), kMapWidthDm));
  }

  m_allySentryPath.pathDeltasY.clear();
  for (int i = 0; i < data.offset_y_size(); ++i) {
    m_allySentryPath.pathDeltasY.append(
        normalizeCoord(static_cast<float>(data.offset_y(i)),kMapHeightDm));
  }
  emit sentryPathUpdated();
}

void GameData::resetDamageStats() {
  m_damageHistory.clear();
  m_redTeamStats = TeamDamageStats();
  m_blueTeamStats = TeamDamageStats();
  emit injuryStatsUpdated();  // 伤害统计属性（redTotalDamage/blueTotalDamage）刷新
  emitDataChanged();
}

void GameData::updateDamageStats() {
  // 重新计算伤害统计
  m_redTeamStats = TeamDamageStats();
  m_blueTeamStats = TeamDamageStats();

  for (const DamageRecord &record : m_damageHistory) {
    RobotData *attacker = findRobotById(record.attackerId);
    if (!attacker)
      continue;

    TeamDamageStats *stats = nullptr;
    if (attacker->team == TeamColor::RED) {
      stats = &m_redTeamStats;
    } else {
      stats = &m_blueTeamStats;
    }

    if (stats) {
      stats->totalDamageDealt += record.damage;
    }
  }
  emit injuryStatsUpdated();
  emitDataChanged();
}

QMap<int, quint32> GameData::getDamageByRobot() const {
  QMap<int, quint32> map;
  for (const DamageRecord &rec : m_damageHistory) {
    int id = static_cast<int>(rec.attackerId);
    if (id <= 0) continue;
    map[id] = map.value(id, 0) + static_cast<quint32>(rec.damage);
  }
  return map;
}

void GameData::setKickedAll(bool value) {
  if (m_kickedAll == value)
    return;
  m_kickedAll = value;
  emit kickAllStateChanged(m_kickedAll);
  // 驱动 Out 弹窗：true -> Show, false -> Dismiss
  if (m_popupStateMachine) {
    if (m_kickedAll) {
      m_popupStateMachine->submitIntent(Popup::PopupType::Out,
                                        Popup::PopupPriority::Critical,
                                        Popup::PopupIntent::Show);
    } else {
      m_popupStateMachine->submitIntent(Popup::PopupType::Out,
                                        Popup::PopupPriority::Critical,
                                        Popup::PopupIntent::Dismiss);
    }
  }
  emitDataChanged();
}

/**
 * @brief 定时更新函数
 * @details 处理复活倒计时、热量冷却、比赛时间递减等逻辑。
 */
void GameData::update() {
  // 更新机器人状态
  bool currentRobotChanged = false;

  // 比赛时间由外部权威来源（例如 NetworkManager -> updateGameState）写入时
  // 禁止本地自行递减以避免与网络写入冲突导致视觉"横跳"。
  // 仅当 m_useExternalGameClock == false 时启用本地倒计时（可用于无外部时间源的离线模式）。
  if (!m_useExternalGameClock) {
        if (isGameActive() && m_gameState.gameTime > 0) {
          m_gameState.gameTime--;
          emitRuneVoicePromptIfDue();
          // 发出倒计时更新，确保 UI 持续刷新剩余时间
          emit gameTimeUpdated(m_gameState.gameTime);
          if (m_gameState.gameTime <= 0) {
            m_gameState.gameEnded = true;
            // 进入 0 时补发比赛状态更新，驱动 UI 切换到结算或结束显示
            emit gameStateUpdated();
          }
        }
    }

  emitDataChanged();
  if (currentRobotChanged) {
      emit myRobotUpdated();
  }
}

// 给演示机器人一份合理的初始状态：血量、在线状态、位置。
// 这样顶部栏、Tab、小地图都能看到机器人，而不是一片离线/空白。
void GameData::applyDemoRobotSnapshot() {
  for (RobotData &robot : m_robots) {
    const quint16 maxHp = robotTabDefaultMaxHp(robot.type);
    robot.maxHP = maxHp;
    robot.currentHP = maxHp;
    robot.status = RobotStatus::NORMAL;
    robot.level = 3;
    robot.tabStaticConnected = true;
    robot.isClientConnected = true;
    robot.isControllerConnected = true;
    robot.currentHeat = 0;
    robot.heatLimit = 400;
    robot.maxPower = 1200;
    robot.shootSpeedLimit = 25.0f;
    robot.lastUpdateTime = QDateTime::currentDateTime();

    const DemoHome home = demoHomeForId(robot.robotId);
    robot.posX = static_cast<float>(home.cx);
    robot.posY = static_cast<float>(home.cy);
    robot.angle = 0.0f;
    robot.isHighLight = 0;
  }
  emitDataChanged();
  emit myRobotUpdated();
}

// 每 100ms 推进演示机器人的位置，并发信号让 QML 小地图刷新。
// 默认让演示车「停在原地」，只有被操作手用 WASD 驾驶的那台才会动——
// 否则五台车一起绕椭圆巡航，操作手会以为「按了键没反应，车自己乱跑」。
// 想看原来的巡航演示，启动前设 RM_DEMO_ORBIT=1。
void GameData::updateDemoRobotPositions() {
  if (!m_demoMode) return;

  static const bool orbitDemo = qEnvironmentVariableIsSet("RM_DEMO_ORBIT");
  if (!orbitDemo) {
    return;
  }

  const qreal t = static_cast<qreal>(m_demoClock.elapsed()) / 1000.0;
  for (RobotData &robot : m_robots) {
    // 被操作手用 WASD 驾驶的车保持手动位置，不再被椭圆轨迹拉回。
    if (robot.robotId == m_demoDrivenRobotId) {
      continue;
    }
    const DemoHome home = demoHomeForId(robot.robotId);
    const qreal theta = home.phase + t * home.speed;
    robot.posX = static_cast<float>(home.cx + home.rx * qCos(theta));
    robot.posY = static_cast<float>(home.cy + home.ry * qSin(theta));
    // 朝向沿轨迹切线方向，让地图箭头跟着转向。
    robot.angle = static_cast<float>(qRadiansToDegrees(qAtan2(
        home.ry * qCos(theta), -home.rx * qSin(theta))));
  }

  // QML 小地图的槽会整体重建标记列表，一次刷新即可，避免逐个机器人重复重建。
  emit robotPositionUpdated(m_currentRobotId, 0.0f, 0.0f, 0.0f, 0);
}

void GameData::setDemoMode(bool enabled) {
  if (m_demoMode == enabled) return;
  m_demoMode = enabled;
  if (enabled) {
    m_demoDrivenRobotId = 0;
    applyDemoRobotSnapshot();
    m_demoClock.restart();
  } else {
    m_demoDrivenRobotId = 0;
  }
  emit demoModeChanged();
}

// 演示模式手动驾驶：把键鼠掩码换算成地图坐标增量，驱动当前选中的车。
// W/S 沿地图 Y 轴、A/D 沿 X 轴平移（场地 28m x 15m），朝向跟随移动方向。
// keyMask 位定义与 MainWindow::keyboardMouseBitForKey 一致。
void GameData::driveDemoRobot(int keyMask) {
  if (!m_demoMode || keyMask == 0) {
    return;
  }

  RobotData *robot = findRobotById(m_currentRobotId);
  if (!robot) {
    if (qEnvironmentVariableIsSet("RM_KEYBOARD_MOUSE_TRACE")) {
      qInfo() << "[demo-drive] no robot for currentRobotId=" << m_currentRobotId;
    }
    return;
  }

  if (qEnvironmentVariableIsSet("RM_KEYBOARD_MOUSE_TRACE")) {
    qInfo() << "[demo-drive] id=" << robot->robotId << "mask=" << keyMask
            << "pos=" << robot->posX << robot->posY;
  }

  constexpr float kMapWidthM = 28.0f;
  constexpr float kMapHeightM = 15.0f;
  constexpr float kStepM = 0.05f; // 每帧推进距离（键鼠定时器 13ms，约 3.8m/s）

  float dx = 0.0f;
  float dy = 0.0f;
  if (keyMask & (1 << 0)) dy += kStepM; // W：车头向北 = 场地 y 增大
  if (keyMask & (1 << 1)) dy -= kStepM; // S
  if (keyMask & (1 << 2)) dx -= kStepM; // A
  if (keyMask & (1 << 3)) dx += kStepM; // D

  if (dx == 0.0f && dy == 0.0f) {
    return;
  }

  // 斜向移动时归一化，避免对角线速度超过直线。
  const float length = std::sqrt(dx * dx + dy * dy);
  dx = dx / length * kStepM;
  dy = dy / length * kStepM;

  robot->posX = qBound(0.2f, robot->posX + dx, kMapWidthM - 0.2f);
  robot->posY = qBound(0.2f, robot->posY + dy, kMapHeightM - 0.2f);
  robot->angle = static_cast<float>(
      qRadiansToDegrees(std::atan2(static_cast<double>(dy),
                                   static_cast<double>(dx))));
  robot->lastUpdateTime = QDateTime::currentDateTime();
  m_demoDrivenRobotId = robot->robotId;

  // 让小地图重建标记列表（地图是 miniMapMarkers 属性的订阅者）。
  emit robotPositionUpdated(robot->robotId, robot->posX, robot->posY,
                            robot->angle, robot->isHighLight);
}

void GameData::rotateDemoRobot(int dx, int dy)
{
  RobotData *robot = findRobotById(m_currentRobotId);
  if (!robot)
    return;
  // 鼠标左右 → 偏航角，上下 → 保留（暂不影响地图上的朝向）
  robot->angle = std::fmod(robot->angle + static_cast<float>(dx) * 0.6f, 360.0f);
  if (qEnvironmentVariableIsSet("RM_KEYBOARD_MOUSE_TRACE")) {
    qInfo() << "[demo-rotate] dx=" << dx << "angle=" << robot->angle;
  }
  if (robot->angle < 0.0f)
    robot->angle += 360.0f;
  emit robotPositionUpdated(robot->robotId, robot->posX, robot->posY,
                            robot->angle, robot->isHighLight);
}


void GameData::pushBattleEvent(const QString &text, const QString &color)
{
  const int sec = m_gameState.gameTime;
  QVariantMap e;
  e["time"] = QStringLiteral("%1:%2").arg(sec / 60).arg(sec % 60, 2, 10, QChar('0'));
  e["text"] = text;
  e["color"] = color;
  m_battleEvents.prepend(e);
  while (m_battleEvents.size() > 8)
    m_battleEvents.removeLast();
  emit battleEventsChanged();
}

void GameData::demoKillRobot(int robotId)
{
  RobotData *robot = findRobotById(robotId);
  if (!robot)
    return;

  // 空中系统（6 号）没有血量，不能被击毁
  if ((robotId % 100) == 6) {
    qInfo() << "[demo] ignore kill for aerial system" << robotId;
    return;
  }
  robot->currentHP = 0;
  robot->status = RobotStatus::DESTROYED;
  emit dataChanged();
  emit robotPositionUpdated(robot->robotId, robot->posX, robot->posY,
                            robot->angle, robot->isHighLight);
  qInfo() << "[demo] kill robot" << robotId;
  const QString typeText =
      (robot->type == RobotType::HERO) ? QStringLiteral("重装")
    : (robot->type == RobotType::SENTRY) ? QStringLiteral("哨兵")
    : (robot->type == RobotType::AERIAL) ? QStringLiteral("空中系统")
    : QStringLiteral("步兵");
  pushBattleEvent(QStringLiteral("%1 %2 号%3 被击毁")
                      .arg(robot->team == TeamColor::BLUE ? "蓝" : "红")
                      .arg(robotId % 100)
                      .arg(typeText),
                  robot->team == TeamColor::BLUE ? "#17dd56" : "#ff6b6b");

  // 演示复活：10 秒后按 20% 血量复活（RMUC 规则），方便看复活播报
  const int reviveId = robotId;
  const int reviveHp = qMax(1, static_cast<int>(robot->maxHP * 0.2));
  QTimer::singleShot(10000, this, [this, reviveId, reviveHp]() {
    RobotData *r = findRobotById(reviveId);
    if (!r)
      return;
    r->currentHP = reviveHp;
    r->status = RobotStatus::NORMAL;
    emit dataChanged();
    emit robotPositionUpdated(r->robotId, r->posX, r->posY, r->angle,
                              r->isHighLight);
    emit robotDataUpdated(reviveId);
    qInfo() << "[demo] revive robot" << reviveId << "hp" << reviveHp;
    pushBattleEvent(QStringLiteral("%1 %2 号已复活")
                        .arg(r->team == TeamColor::BLUE ? "蓝" : "红")
                        .arg(reviveId % 100), "#7ED957");
  });
}


void GameData::demoActivateRune(int type)
{
  // 手册：小能量机关激活给全队 45 秒攻击增益；大能量机关给攻/防/冷却
  const bool big = (type != 0);
  m_runeData.type = big ? 1 : 0;
  m_runeData.status = 3;
  m_runeData.activatedArms = big ? 10 : 6;
  m_runeData.averageRings = big ? 8.5f : 6.1f;
  m_runeData.activationStartRemainingTime = m_gameState.gameTime;

  if (big) {
    m_runeBuffLeft[0] = 45;   // 攻击
    m_runeBuffLeft[1] = 45;   // 防御
    m_runeBuffLeft[2] = 60;   // 冷却
  } else {
    m_runeBuffLeft[0] = 45;
    m_runeBuffLeft[1] = 0;
    m_runeBuffLeft[2] = 0;
  }
  m_runeBuffAccMs = 0.0;

  emit runeStatusChanged(m_runeData);
  emit runeBuffTick();
  qInfo() << "[demo] rune activated type" << type;
  pushBattleEvent(QStringLiteral("%1能量机关被激活").arg(big ? "大" : "小"),
                  "#FFAA00");
}

void GameData::demoTeleportToCard(const QString &cardId)
{
  RobotData *robot = findRobotById(m_currentRobotId);
  if (!robot)
    return;

  // 卡坐标从 FieldLayout2027 的静态表取（归一化 → 米）
  static const QHash<QString, QPointF> kCards = [] {
    QHash<QString, QPointF> h;
    const QVariantList cards = RM::Field2027::cards();
    for (const QVariant &v : cards) {
      const QVariantMap m = v.toMap();
      h.insert(m.value("id").toString(),
               QPointF(m.value("x").toDouble() * RM::Field2027::kFieldW,
                       m.value("y").toDouble() * RM::Field2027::kFieldH));
    }
    return h;
  }();

  const auto it = kCards.constFind(cardId);
  if (it == kCards.constEnd())
    return;

  robot->posX = static_cast<float>(it->x());
  robot->posY = static_cast<float>(it->y());
  m_demoDrivenRobotId = robot->robotId;   // 别被演示巡游拉回去
  emit robotPositionUpdated(robot->robotId, robot->posX, robot->posY,
                            robot->angle, robot->isHighLight);
  qInfo() << "[demo] teleport robot" << robot->robotId << "to card" << cardId
          << robot->posX << robot->posY;
}



int GameData::sentryMaxHp() const
{
  return (m_sentryMode == 1) ? 200 : 400;
}

int GameData::sentryHeatCap() const
{
  return (m_sentryMode == 1) ? 100 : 260;
}

int GameData::sentryHeatCool() const
{
  return (m_sentryMode == 1) ? 10 : 30;
}

int GameData::sentryPowerCap() const
{
  return (m_sentryMode == 1) ? 60 : 100;
}


void GameData::requestSentryPopup()
{
  if (!m_popupStateMachine || m_sentryModeChosen)
    return;
  m_popupStateMachine->submitIntent(Popup::PopupType::SentryMode,
                                    Popup::PopupPriority::Critical,
                                    Popup::PopupIntent::Show);
  qInfo() << "[sentry] popup requested";
}

void GameData::dismissSentryPopup()
{
  if (!m_popupStateMachine)
    return;
  m_popupStateMachine->submitIntent(Popup::PopupType::SentryMode,
                                    Popup::PopupPriority::Critical,
                                    Popup::PopupIntent::Dismiss);
}

void GameData::setSentryMode(int mode)
{
  // 一次性选择：确定后不允许再更改
  if (m_sentryModeChosen) {
    qInfo() << "[sentry] mode already locked ->" << m_sentryMode;
    return;
  }
  mode = (mode == 1) ? 1 : 0;
  m_sentryMode = mode;
  m_sentryModeChosen = true;

  // 应用属性：自动哨兵 400 血 / 260 热量 / 30 冷却 / 100W；半自动 200 / 100 / 10 / 60W
  for (RobotData &r : m_robots) {
    if ((r.robotId % 100) != 7)
      continue;
    r.maxHP = static_cast<quint16>(sentryMaxHp());
    if (r.currentHP > r.maxHP || r.currentHP <= 0)
      r.currentHP = r.maxHP;
    emit robotDataUpdated(r.robotId);
  }

  dismissSentryPopup();
  pushBattleEvent(QStringLiteral("哨兵切换为%1控制")
                      .arg(mode == 0 ? "自动" : "半自动"),
                  mode == 0 ? "#7ED957" : "#FFD166");
  emit sentryModeChanged();
  qInfo() << "[sentry] mode ->" << mode;
}

void GameData::demoBufferTick()
{
  // 演示用缓冲能量：移动时按 110 W 出力，超出机型上限就扣能量；
  // 静止回充 8 J/s；耗尽断电 5 秒后回满。真机时该值来自 0x0201。
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  for (RobotData &r : m_robots) {
    if (r.currentHP == 0 && r.status == RobotStatus::DESTROYED)
      continue;

    // 上限固定 60 J
    if (r.maxBufferEnergy < 60)
      r.maxBufferEnergy = 60;
    const quint16 cap = r.maxBufferEnergy;

    // 首次初始化：直接给满
    const QString key = QString::number(r.robotId);
    if (!m_demoPrevPos.contains(key)) {
      m_demoPrevPos[key] = QPointF(r.posX, r.posY);
      r.bufferEnergy = cap;
      continue;
    }

    if (r.demoPowerOffUntilMs > now) {
      r.bufferEnergy = 0;
      continue;
    }
    if (r.demoPowerOffUntilMs != 0 && r.demoPowerOffUntilMs <= now) {
      // 断电结束，回满
      r.demoPowerOffUntilMs = 0;
      r.bufferEnergy = cap;
    }

    const QPointF prev = m_demoPrevPos.value(key);
    const double moved = QLineF(prev, QPointF(r.posX, r.posY)).length();
    m_demoPrevPos[key] = QPointF(r.posX, r.posY);

    const bool moving = moved > 0.002;
    const double power = moving ? 110.0 : 25.0;
    const double limit = (r.type == RobotType::HERO) ? 90.0
                       : (r.type == RobotType::SENTRY ? 100.0 : 75.0);

    if (power > limit) {
      const double e = static_cast<double>(r.bufferEnergy) - (power - limit) * 0.1;
      if (e <= 0.0) {
        r.bufferEnergy = 0;
        r.demoPowerOffUntilMs = now + 5000;
        qInfo() << "[demo] buffer depleted, power off" << r.robotId;
      } else {
        r.bufferEnergy = static_cast<quint16>(e);
      }
    } else if (r.bufferEnergy < cap) {
      r.bufferEnergy = static_cast<quint16>(qMin<int>(cap, r.bufferEnergy + 0.8));
    }
  }
}

void GameData::onUpdateTimer() {
    // 能量机关增益倒计时（每 100 ms 累加，满 1 秒扣一次）
    if (m_runeBuffLeft[0] > 0 || m_runeBuffLeft[1] > 0 || m_runeBuffLeft[2] > 0) {
        m_runeBuffAccMs += 100.0;
        if (m_runeBuffAccMs >= 1000.0) {
            m_runeBuffAccMs -= 1000.0;
            for (int i = 0; i < 3; ++i) {
                if (m_runeBuffLeft[i] > 0)
                    m_runeBuffLeft[i] -= 1;
            }
            emit runeBuffTick();
            if (m_runeBuffLeft[0] == 0 && m_runeBuffLeft[1] == 0 &&
                m_runeBuffLeft[2] == 0) {
                m_runeData.status = 1;
                emit runeStatusChanged(m_runeData);
            }
        }
    }

    // 演示模式：驱动模拟机器人移动（收到真实位置包后自动停止）
    if (m_demoMode) {
      updateDemoRobotPositions();
      demoBufferTick();

      // 金币里程碑（手册表 5-6）：04:59/03:59/02:59/01:59 各 +100，00:59 +300
      const int t = m_gameState.gameTime;
      static const int kMarks[] = {299, 239, 179, 119, 59};
      static const int kAdds[] = {100, 100, 100, 100, 300};
      static int lastMark = 9999;
      for (int i = 0; i < 5; ++i) {
        if (t <= kMarks[i] && lastMark > kMarks[i]) {
          m_redEconomy += kAdds[i];
          m_blueEconomy += kAdds[i];
          lastMark = kMarks[i];
          emit economyUpdated();
          emit currentTeamEconomyChanged();
          qInfo() << "[demo] gold +" << kAdds[i] << "remain" << t;
          pushBattleEvent(QStringLiteral("金币 +%1（双方）").arg(kAdds[i]), "#FFD166");
          break;
        }
      }
    }

    // 2027 占点状态机：4 个控制点，100 ms 推进一步（5 s 夺取 / 5 s 临时转完全）
    {
        QVector<RM::ControlPointRobot> cpRobots;
        cpRobots.reserve(m_robots.size());
        for (const auto &robot : m_robots) {
            RM::ControlPointRobot r;
            r.team = (robot.team == TeamColor::RED) ? 0 : 1;
            r.x = robot.posX;
            r.y = robot.posY;
            r.alive = robot.currentHP > 0 && robot.status != RobotStatus::DESTROYED;
            cpRobots.append(r);
        }
        m_controlPointModel.tick(0.1, cpRobots);
        const QVariantList states = m_controlPointModel.states();
        // 占点播报：控制方变化 / 临时↔完全
        for (const QVariant &v : states) {
            const QVariantMap m = v.toMap();
            const QString id = m.value("id").toString();
            const QString name = m.value("name").toString();
            const int ctrl = m.value("controller").toInt();
            const QString ctl = m.value("control").toString();

            const bool hadCtrl = m_prevCpController.contains(id);
            const int prevCtrl = hadCtrl ? m_prevCpController.value(id) : -2;
            const QString prevCtl = m_prevCpControl.value(id);

            if (hadCtrl && ctrl != prevCtrl) {
                if (ctrl >= 0) {
                    pushBattleEvent(QStringLiteral("%1 被%2方夺取")
                                        .arg(name)
                                        .arg(ctrl == 0 ? "红" : "蓝"),
                                    ctrl == 0 ? "#ff6b6b" : "#7FB6E8");
                } else if (prevCtrl >= 0) {
                    pushBattleEvent(QStringLiteral("%1 失守（进入中立）").arg(name),
                                    "#ffb13b");
                }
            } else if (hadCtrl && ctrl >= 0 && ctl != prevCtl && !prevCtl.isEmpty()) {
                if (ctl == QStringLiteral("full"))
                    pushBattleEvent(QStringLiteral("%1 完全控制").arg(name), "#7ED957");
                else if (ctl == QStringLiteral("temporary"))
                    pushBattleEvent(QStringLiteral("%1 临时控制").arg(name), "#FFD166");
            }
            m_prevCpController[id] = ctrl;
            m_prevCpControl[id] = ctl;
        }
        if (states != m_controlPointStates) {
            m_controlPointStates = states;
            emit controlPointsChanged();
        }

        // 控制度累计：同时控双方前哨 +1/s、双方基地 +3/s（只增不减）
        const int beforeRed = static_cast<int>(m_localControlDegree[0]);
        const int beforeBlue = static_cast<int>(m_localControlDegree[1]);
        m_localControlDegree[0] += m_controlPointModel.controlRate(0) * 0.1;
        m_localControlDegree[1] += m_controlPointModel.controlRate(1) * 0.1;
        if (beforeRed != static_cast<int>(m_localControlDegree[0]) ||
            beforeBlue != static_cast<int>(m_localControlDegree[1])) {
            emit gameStateUpdated();      // 顶栏"控制度 N"跟着涨
        }

        // 基地无敌：己方完全控制己方前哨控制点 → 护盾激活
        for (int t = 0; t < 2; ++t) {
            const bool inv = m_controlPointModel.baseInvincible(t);
            if (inv != m_lastCpInvincible[t]) {
                m_lastCpInvincible[t] = inv;
                emit baseHealthUpdatedProxy();
            }
        }
    }

    // 更新脱战状态 (6秒无伤害且无射击视为脱战)
    QDateTime now = QDateTime::currentDateTime();
    for (auto &robot : m_robots) {
        if (robot.currentHP <= 0 || robot.status == RobotStatus::DESTROYED || robot.status == RobotStatus::OFFLINE) {
            continue;
        }
        if (!robot.isOutOfCombat) {
            bool safeFromDamage = !robot.lastDamageTime.isValid() || robot.lastDamageTime.msecsTo(now) > 6000;
            bool safeFromFire = !robot.lastFireTime.isValid() || robot.lastFireTime.msecsTo(now) > 6000;

            if (safeFromDamage && safeFromFire) {
                robot.isOutOfCombat = true;
                emit robotDataUpdated(robot.robotId);
            }
        }
    }
    update();
}

// 私有辅助方法实现
RobotData *GameData::findRobotById(quint8 robotId) {
  for (auto &robot : m_robots) {
    if (robot.robotId == robotId) {
      return &robot;
    }
  }
  return nullptr;
}

BuffPointData *GameData::findBuffPointById(quint8 pointId) {
  for (auto &buffPoint : m_buffPoints) {
    if (buffPoint.pointId == pointId) {
      return &buffPoint;
    }
  }
  return nullptr;
}

ModuleStatusData *GameData::findModuleByName(const QString &moduleName) {
  for (auto &module : m_moduleStatus) {
    if (QString::fromUtf8(module.moduleName) == moduleName) {
      return &module;
    }
  }
  return nullptr;
}

void GameData::updateRobotHealth(quint8 id, quint16 hp) {
  RobotData *robot = findRobotById(id);
  if (robot) {
    robot->currentHP = hp;
    robot->currentRoundMaxHP = qMax(robot->currentRoundMaxHP, hp);
    emit robotDataUpdated(id);
    if (id == m_currentRobotId) {
        emit myRobotUpdated();
    }
  }
}

void GameData::updateRobotHeat(quint8 id, quint16 heat) {
  RobotData *robot = findRobotById(id);
  if (robot) {
    robot->currentHeat = heat;
    // 立即进行热量超限检查
    checkHeatLimit(robot);
    emit robotDataUpdated(id);
    if (id == m_currentRobotId) {
        emit myRobotUpdated();
    }
  }
}

void GameData::updateRobotPower(quint8 id, quint16 power) {
  RobotData *robot = findRobotById(id);
  if (robot) {
    robot->power = power;
    emit robotDataUpdated(id);
    if (id == m_currentRobotId) {
        emit myRobotUpdated();
    }
  }
}

void GameData::updateRobotLevel(quint8 id, quint16 level) {
  RobotData *robot = findRobotById(id);
  if (robot) {
    robot->level = level;
    // 等级改变可能影响最大血量、热量上限等，这里简单更新等级
    emit robotDataUpdated(id);
    if (id == m_currentRobotId) {
        emit myRobotUpdated();
    }
  }
}

void GameData::updateRobotBuffer(quint8 id, quint16 buffer) {
  RobotData *robot = findRobotById(id);
  if (robot) {
    robot->bufferEnergy = buffer;
    emit robotDataUpdated(id);
    if (id == m_currentRobotId) {
        emit myRobotUpdated();
    }
  }
}


void GameData::setFortressBonusAmmo(quint8 id, quint16 ammo) {
  RobotData *robot = findRobotById(id);
  if (robot) {
    robot->fortressBonusAmmo = ammo;
    emit robotDataUpdated(id);
    if (id == m_currentRobotId) { // 使用 m_currentRobotId 而不是 m_myRobotId，因为 getMyRobot 使用的是 getRobotInfo(m_currentRobotId)
         emit myRobotUpdated();
    }
  }
}

// 已取消控制区/额外弹药字段，仅保留堡垒与允许发弹量

void GameData::setAllowedAmmo17mm(quint8 id, quint16 ammo) {
  RobotData *robot = findRobotById(id);
  if (robot) {
    robot->allowedAmmo17mm = ammo;
    emit robotDataUpdated(id);
    if (id == m_currentRobotId) {
         emit myRobotUpdated();
    }
  }
}

void GameData::setAllowedAmmo42mm(quint8 id, quint16 ammo) {
  RobotData *robot = findRobotById(id);
  if (robot) {
    robot->allowedAmmo42mm = ammo;
    emit robotDataUpdated(id);
    if (id == m_currentRobotId) {
         emit myRobotUpdated();
    }
  }
}

void GameData::setSpeedOverLimit(quint8 id, bool overLimit, quint16 lockSeconds) {
  // 仅供模拟器和界面调试注入状态，不接入正式比赛判罚链路。
  RobotData *robot = findRobotById(id);
  if (robot) {
    if (overLimit) {
        // 未提供受支持的锁定时长时，按永久锁定处理。
        robot->speedLockState = SpeedLockState::PermanentLocked;
        if (lockSeconds == 15) robot->speedLockState = SpeedLockState::Locked15s;
        else if (lockSeconds == 20) robot->speedLockState = SpeedLockState::Locked20s;
        else if (lockSeconds > 20) robot->speedLockState = SpeedLockState::PermanentLocked;
    } else {
        robot->speedLockState = SpeedLockState::Normal;
    }
    robot->speedLockSeconds = lockSeconds;
    emit robotDataUpdated(id);
    if (id == m_currentRobotId) {
         emit myRobotUpdated();
    }
  }
}

void GameData::setRobotType(quint8 id, int type) {
  RobotData *robot = findRobotById(id);
  if (robot) {
    robot->type = static_cast<RobotType>(type);
    robot->shootSpeedLimit = robotShootSpeedLimit(robot->type);
    robot->tabShootSpeedLimit = robotTabShootSpeedLimit(robot->type);
    emit robotDataUpdated(id);
    if (id == m_currentRobotId) {
         emit myRobotUpdated();
    }
  }
}

void GameData::setRobotHeat(quint8 id, quint16 heat) {
  RobotData *robot = findRobotById(id);
  if (robot) {
    robot->currentHeat = heat;
    m_lastLocalHeatSet = QDateTime::currentDateTime();
    emit robotDataUpdated(id);
    if (id == m_currentRobotId) {
      emit myRobotUpdated();
    }
  }
}

void GameData::toggleCurrentRobotOutOfCombat() {
  RobotData *robot = findRobotById(m_currentRobotId);
  if (!robot) {
    return;
  }

  robot->isOutOfCombat = !robot->isOutOfCombat;
  if (!robot->isOutOfCombat) {
    QDateTime now = QDateTime::currentDateTime();
    robot->lastDamageTime = now;
    robot->lastFireTime = now;
  }

  emit robotDataUpdated(robot->robotId);
  emit myRobotUpdated(); // 显式通知"我的机器人"面板更新
  emitDataChanged();
}

void GameData::setTeamLevelCap(TeamColor team, int cap) {
  if (team == TeamColor::RED)
    m_redLevelCap = cap;
  else
    m_blueLevelCap = cap;
  emitDataChanged();
  emit myRobotUpdated();
}

void GameData::setTeamDefenseBonus(TeamColor team, int percent) {
  if (team == TeamColor::RED)
    m_redDefenseBonusPercent = percent;
  else
    m_blueDefenseBonusPercent = percent;
  for (auto &robot : m_robots) {
    if (robot.team != team)
      continue;
    if (percent > 0)
      robot.buffMask |= 0x04;
    else
      robot.buffMask &= ~0x04;
    emit robotDataUpdated(robot.robotId);
  }
  emitDataChanged();
  emit myRobotUpdated();
}

void GameData::incrementAmmo17mmExchangeCount() {
  m_ammo17mmExchangeCount+=100;
  emit exchangeCountsUpdated();
}

void GameData::incrementAmmo42mmExchangeCount() {
  m_ammo42mmExchangeCount+=10;
  emit exchangeCountsUpdated();
}

// === 消息系统实现 ===

QVariantList GameData::getSystemMessages() const {
  return m_systemMessages;
}

QVariantList GameData::getRobotMessages() const {
  QVariantList list;
  for (const QString &msg : m_robotMessages) {
    list.append(msg);
  }
  return list;
}

void GameData::addSystemMessage(const QString &message) {
  addSystemMessage(message, QString());
}

void GameData::addSystemMessage(const QString &message, const QString &color) {
  if (message.isEmpty())
    return;

  // 在开头添加时间戳
  QString timeStamp = QString("%1:%2")
                          .arg(m_gameState.gameTime / 60)
                          .arg(m_gameState.gameTime % 60, 2, 10, QChar('0'));
  QString fullMessage = timeStamp + " " + message;

  QVariantMap messageItem;
  messageItem["text"] = fullMessage;
  messageItem["color"] = normalizedSystemMessageColor(color);
  m_systemMessages.append(messageItem);

  qInfo() << "[SystemMessage]" << "text=" << fullMessage
          << "requestedColor=" << color
          << "storedColor=" << messageItem.value("color").toString();

  // 限制最大消息数量
  while (m_systemMessages.size() > MAX_MESSAGES) {
    m_systemMessages.removeFirst();
  }

  emit systemMessagesChanged();
  emit systemMessageReceived(fullMessage);
}

void GameData::addRobotMessage(const QString &message) {
  if (message.isEmpty())
    return;

  m_robotMessages.append(message);

  // 限制最大消息数量
  while (m_robotMessages.size() > MAX_MESSAGES) {
    m_robotMessages.removeFirst();
  }

  emit robotMessagesChanged();
}

//QML 通过属性绑定访问 gameData.myRobot
QVariantMap GameData::getMyRobot() const { return getRobotInfo(m_currentRobotId); }

int GameData::getMyRobotId() const { return m_currentRobotId; }

void GameData::updateRefereeWarning(const robomaster::RefereeWarningData &data) {
    // 统一收口处理判罚逻辑

    // 1. 数据清洗/去重
    // 可以添加逻辑：如果在短时间内收到相同内容的警告（来自不同源），则忽略
    // 目前简单实现：只要收到就分发

    // 2. 更新内部状态 (黄牌计数等)
    if (data.offending_robot_id() > 0) {
        int robotId = data.offending_robot_id();
        RobotData *robot = findRobotById(robotId);

        if (robot) {
            // PenaltyInfo: 1=黄牌，2=双方黄牌；两者对当前机器人都按一次黄牌累计。
            // 仅在明确指向某机器人的情况下更新
            if (data.level() == 1 ) {
                // 兼容旧逻辑：每次警告视为一次新的违规事件，执行累加
                // 注意：由于是UDP，可能存在重包问题，理想情况应结合 count 字段做去重
                // 这里暂按旧逻辑处理：收到一次加一次
                int increment = 1;

                if (robot->type == RobotType::ENGINEER) {
                     // 旧版工程机器人上限2张（RM2027 该位为保留位）
                    if (robot->yellowCardCount < 2) robot->yellowCardCount = data.total_penalty_num(); // 直接使用总数字段，避免重包导致的重复累加问题
                    //如果是当前机器人，则显示系统消息
                    if (robotId == m_currentRobotId)
                    addSystemMessage(QString("黄牌已累计%1张，累计达2张将罚下机器人").arg(robot->yellowCardCount), "#d52424");
                } else {
                     // 其他机器人上限3张
                    if (robot->yellowCardCount < 3) robot->yellowCardCount = data.total_penalty_num(); // 直接使用总数字段，避免重包导致的重复累加问题
                    if (robotId == m_currentRobotId)
                    addSystemMessage(QString("黄牌已累计%1张，累计达3张将罚下机器人").arg(robot->yellowCardCount), "#d52424");
                }

                emit robotDataUpdated(robotId);
                if (robotId == m_currentRobotId) {
                    emit myRobotUpdated();
                }
            }

            // 处理超热量惩罚 (Level 5)
            if (data.level() == 5) {
                // 如果收到超热量警告，调用 checkHeatLimit 并标记 penaltyConfirmed=true
                // 这样如果热量确实超过 Q2，就会触发 permanent lock 标记
                checkHeatLimit(robot, true);

                // 通知 UI 更新状态
                emit robotDataUpdated(robotId);
                if (robotId == m_currentRobotId) {
                    emit myRobotUpdated();
                }
            } else {
                // 检查是否为射速超限惩罚 (Level 未知，假设非 Level 5/1/2 即可能为其他)
                // 或者我们直接检查：如果收到任意判罚 且 当前射速 > 射速上限，则判定为射速超限
                if (robot->muzzleVelocity > robot->shootSpeedLimit) {
                     checkSpeedLimit(robot, true);

                     // 通知 UI 更新状态
                     emit robotDataUpdated(robotId);
                     if (robotId == m_currentRobotId) {
                         emit myRobotUpdated();
                     }
                }
            }
        }
    }

    emit refereeWarningUpdated(data);
}

// ==================== 自定义 UI 数据支持 (CustomByteBlock) ====================

RobotData& GameData::getRobotDataRef(quint8 robotId) {
    for (auto& robot : m_robots) {
        if (robot.robotId == robotId) {
            return robot;
        }
    }
    // 如果找不到，添加到列表中
    RobotData newRobot;
    newRobot.robotId = robotId;
    m_robots.append(newRobot);
    return m_robots.last();
}

QVariantMap GameData::getMyRobotCustomData() const {
    QVariantMap data;

    quint8 myId = m_currentRobotId;
    if (myId == 0 && !m_robots.isEmpty()) {
        myId = m_robots.first().robotId;
    }

    const RobotData* robot = getRobotById(myId);
    if (!robot) {
        return data;
    }

    data["fricEnabled"] = robot->fricEnabled;
    data["rammerEnabled"] = robot->rammerEnabled;
    data["chassisMode"] = robot->chassisMode;
    data["spinMode"] = robot->spinMode;
    data["followMode"] = robot->followMode;
    data["chassisProtect"] = robot->chassisProtect;
    data["chassisWarning"] = robot->chassisWarning;
    data["superCapEnergy"] = robot->superCapEnergyPercent;
    data["gimbalChassisAngle"] = robot->gimbalChassisAngle;
    data["targetDistance"] = robot->targetDistance;
    data["ballisticCompensation"] = robot->ballisticCompensation;

    return data;
}

void GameData::setCustomUIEnabled(bool v) {
  if (m_customUIEnabled != v) {
    m_customUIEnabled = v;
    emit customUIEnabledChanged();
  }
}

void GameData::updateSentryCtrlResult(int commandId, int resultCode)
{
  m_sentryCtrlCommandId = commandId;
  m_sentryCtrlResultCode = resultCode;
  emit sentryCtrlResultChanged();

  addSystemMessage(QStringLiteral("哨兵指令 %1 %2")
                       .arg(commandId)
                       .arg(resultCode == 0 ? QStringLiteral("执行成功")
                                            : QStringLiteral("失败(%1)").arg(resultCode)),
                   resultCode == 0 ? "#17dd56" : "#ff6b6b");
}

void GameData::updateMapClickInfo(int mode, int type, int enemyId, float x, float y)
{
  m_mapClickMode = mode;
  m_mapClickType = type;
  m_mapClickEnemyId = enemyId;
  m_mapClickX = x;
  m_mapClickY = y;
  emit mapClickInfoChanged();
}
