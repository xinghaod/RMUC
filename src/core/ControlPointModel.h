// SPDX-License-Identifier: MIT
/**
 * @file ControlPointModel.h
 * @brief RMUC 2027 占点（控制点）状态机：4 个控制点 × 每点 2 张增益卡。
 *
 * 规则（手册 3 / 5.6.4）：
 *   - 控制点 = 2 张增益卡，任意一张被某方机器人踩住，该方即"参与争夺"；
 *   - 对方完全控制的控制点上持续踩住 5 s → 转为本方"临时控制"；
 *   - 临时控制方连续 5 s 没人踩 → 转为完全控制：前哨控制点给对方，基地控制点回原属方；
 *   - 控制度：同时控制双方前哨控制点 +1/s，同时控制双方基地控制点 +3/s（只增不减）；
 *   - 己方完全控制己方前哨控制点 → 己方基地无敌。
 *
 * 本类只做状态机，不碰网络/UI；坐标用米，卡位置与 FieldLayout2027 一致。
 */

#ifndef CONTROLPOINTMODEL_H
#define CONTROLPOINTMODEL_H

#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

namespace RM {

struct ControlPointRobot {
    int team = 0;       // 0=红 1=蓝
    double x = 0.0;     // 米
    double y = 0.0;
    bool alive = true;
};

class ControlPointModel
{
public:
    enum Kind { Outpost = 0, Base = 1 };
    enum Control { None = 0, Full = 1, Temporary = 2 };

    struct Point {
        QString id;
        QString name;
        Kind kind = Outpost;
        int ownerSide = 0;      // 原属方（基地控制点只回它）
        int controller = -1;    // 当前控制方
        int control = Full;
        double progress = 0.0;  // 0~1 夺取进度
        double absent = 0.0;    // 临时控制方离开计时
        double x1 = 0, y1 = 0, x2 = 0, y2 = 0;   // 两张卡（米）
    };

    ControlPointModel() { reset(); }

    void reset()
    {
        m_points.clear();
        addPoint("red_outpost", "红·前哨控制点", Outpost, 0, 10.98, 11.40, 10.80, 7.50);
        addPoint("red_base", "红·基地控制点", Base, 0, 2.41, 7.50, 6.57, 7.50);
        addPoint("blue_outpost", "蓝·前哨控制点", Outpost, 1, 17.02, 3.60, 17.20, 7.50);
        addPoint("blue_base", "蓝·基地控制点", Base, 1, 25.59, 7.50, 21.43, 7.50);
        m_controlDegree[0] = 0.0;
        m_controlDegree[1] = 0.0;
    }

    /// 推进 dt 秒（调用方保证 dt ≤ 1 s）
    void tick(double dt, const QVector<ControlPointRobot> &robots)
    {
        if (dt <= 0.0)
            return;
        for (Point &p : m_points) {
            const bool redOn = cardActive(p, 0, robots);
            const bool blueOn = cardActive(p, 1, robots);

            if (p.control == Full && p.controller >= 0) {
                const int atk = 1 - p.controller;
                const bool atkOn = (atk == 0) ? redOn : blueOn;
                const bool defOn = (p.controller == 0) ? redOn : blueOn;
                if (atkOn && !defOn) {
                    p.progress = qMin(1.0, p.progress + dt / 5.0);
                    if (p.progress >= 1.0) {
                        p.controller = atk;
                        p.control = Temporary;
                        p.progress = 0.0;
                        p.absent = 0.0;
                    }
                } else if (!atkOn) {
                    p.progress = qMax(0.0, p.progress - dt / 5.0);
                }
                // 双方都踩：进度暂停
            } else if (p.control == Temporary && p.controller >= 0) {
                // 手册表 5-21：临时控制的阵地，若"对方机器人不激活构成该阵地的任一增益点
                // 连续 5 s" → 转完全控制。前哨阵地归当前控制方；基地阵地只有原属方能
                // 完全控制，所以 5 s 后回原属方。
                const int other = 1 - p.controller;
                const bool otherOn = (other == 0) ? redOn : blueOn;
                if (!otherOn) {
                    p.absent += dt;
                    if (p.absent >= 5.0) {
                        if (p.kind == Base)
                            p.controller = p.ownerSide;   // 基地：回原属方
                        // 前哨：控制方保持不变，正式转为完全控制
                        p.control = Full;
                        p.progress = 0.0;
                        p.absent = 0.0;
                    }
                } else {
                    p.absent = 0.0;   // 对方回来踩，转化暂停
                }
            }
        }
    }

    /// 用裁判系统下发的阵地控制状态覆盖本地推算。
    /// allyTeam: 0 红 1 蓝；state 取值 0=己方完全 1=己方临时 2=己方未控制
    void applyServerStates(int allyTeam, int rOutpost, int bOutpost,
                           int rBase, int bBase)
    {
        applyOne("red_outpost", allyTeam, rOutpost);
        applyOne("blue_outpost", allyTeam, bOutpost);
        applyOne("red_base", allyTeam, rBase);
        applyOne("blue_base", allyTeam, bBase);
    }

    /// 控制度增速（只增不减，由调用方累加）
    double controlRate(int team) const
    {
        double rate = 0.0;
        if (bothControlledBy(Outpost, team))
            rate += 1.0;
        if (bothControlledBy(Base, team))
            rate += 3.0;
        return rate;
    }

    bool baseInvincible(int team) const
    {
        for (const Point &p : m_points) {
            if (p.kind == Outpost && p.ownerSide == team)
                return p.controller == team && p.control == Full;
        }
        return false;
    }

    QVariantList states() const
    {
        QVariantList out;
        for (const Point &p : m_points) {
            QVariantMap m;
            m["id"] = p.id;
            m["name"] = p.name;
            m["kind"] = (p.kind == Base) ? "base" : "outpost";
            m["side"] = p.ownerSide;
            m["controller"] = p.controller;
            m["control"] = (p.control == Full) ? "full"
                          : (p.control == Temporary ? "temporary" : "none");
            m["progress"] = p.progress;
            m["absent"] = p.absent;
            out.append(m);
        }
        return out;
    }

private:
    void applyOne(const QString &id, int allyTeam, int state)
    {
        for (Point &p : m_points) {
            if (p.id != id)
                continue;
            const bool weControl = (state == 0 || state == 1);
            p.controller = weControl ? allyTeam : (1 - allyTeam);
            p.control = (state == 1) ? Temporary : Full;
            p.progress = 0.0;
            p.absent = 0.0;
            return;
        }
    }

    void addPoint(const char *id, const char *name, Kind kind, int owner,
                  double x1, double y1, double x2, double y2)
    {
        Point p;
        p.id = QString::fromUtf8(id);
        p.name = QString::fromUtf8(name);
        p.kind = kind;
        p.ownerSide = owner;
        p.controller = owner;      // 开局双方各自完全控制
        p.control = Full;
        p.x1 = x1; p.y1 = y1; p.x2 = x2; p.y2 = y2;
        m_points.append(p);
    }

    static bool within(const ControlPointRobot &r, double x, double y, double radius)
    {
        const double dx = r.x - x, dy = r.y - y;
        return dx * dx + dy * dy <= radius * radius;
    }

    bool cardActive(const Point &p, int team, const QVector<ControlPointRobot> &robots) const
    {
        for (const auto &r : robots) {
            if (!r.alive || r.team != team)
                continue;
            if (within(r, p.x1, p.y1, 1.3) || within(r, p.x2, p.y2, 1.3))
                return true;
        }
        return false;
    }

    bool bothControlledBy(Kind kind, int team) const
    {
        int n = 0;
        for (const Point &p : m_points) {
            if (p.kind != kind)
                continue;
            if (p.controller == team && p.control != None)
                ++n;
        }
        return n >= 2;
    }

    QVector<Point> m_points;
    double m_controlDegree[2] = {0.0, 0.0};
};

} // namespace RM

#endif // CONTROLPOINTMODEL_H
