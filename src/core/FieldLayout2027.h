// SPDX-License-Identifier: MIT
/**
 * @file FieldLayout2027.h
 * @brief RMUC 2027 战场固定几何：4 个控制点 / 8 张增益卡 / 增益点 / 禁区。
 *
 * 坐标系：战场 28 m × 15 m，原点在左下角，红方在 x 小的一侧；对外统一给出
 * 归一化坐标（0~1，x/28、y/15），QML 侧再按镜像/翻转处理。
 *
 * 数据来源：《RoboMaster 2027 机甲大师超级对抗赛比赛规则手册 V1.0.0》
 *   - 3.1 / 4.2：基地 (2.41,7.50)、堡垒 (6.57,7.50)、前哨站 (10.98,11.40)、
 *     中央高地 (10.80,7.50)、补给区 (1.40,13.00)、装配区 (13.34,6.84)、
 *     制高点 (1.42,2.82)；
 *   - 5.6.4：4 个控制点、每个 2 张增益卡；9 类增益点（单方/双方）；
 *   - 7.2.3.2 表 7-4：补给/装配为单方禁区，基地/飞镖发射站为双方禁区。
 * 蓝方一律按 180° 中心对称换算，不单独估。
 */

#ifndef FIELDLAYOUT2027_H
#define FIELDLAYOUT2027_H

#include <QVariantList>
#include <QVariantMap>

namespace RM::Field2027 {

constexpr double kFieldW = 28.0;
constexpr double kFieldH = 15.0;

inline double nx(double x) { return x / kFieldW; }
inline double ny(double y) { return y / kFieldH; }
inline double mx(double x) { return (kFieldW - x) / kFieldW; }   // 蓝方 x
inline double my(double y) { return (kFieldH - y) / kFieldH; }   // 蓝方 y

/// 8 张增益卡的坐标（米 → 归一化）
inline QVariantList cards()
{
    struct C { const char *id; const char *name; int side; double x, y; };
    static const C table[] = {
        {"red_outpost",   "红前哨站卡",   0, 10.98, 11.40},
        {"red_central",   "红中央高地卡", 0, 10.80,  7.50},
        {"red_base",      "红基地卡",     0,  2.41,  7.50},
        {"red_fortress",  "红堡垒卡",     0,  6.57,  7.50},
        {"blue_outpost",  "蓝前哨站卡",   1, 17.02,  3.60},
        {"blue_central",  "蓝中央高地卡", 1, 17.20,  7.50},
        {"blue_base",     "蓝基地卡",     1, 25.59,  7.50},
        {"blue_fortress", "蓝堡垒卡",     1, 21.43,  7.50},
    };
    QVariantList out;
    for (const auto &c : table) {
        QVariantMap m;
        m["id"] = QString::fromUtf8(c.id);
        m["name"] = QString::fromUtf8(c.name);
        m["side"] = c.side;
        m["x"] = nx(c.x);
        m["y"] = ny(c.y);
        out.append(m);
    }
    return out;
}

/// 4 个控制点，每个由 2 张卡组成；x/y 取两张卡的中点作为显示锚点
inline QVariantList controlPoints()
{
    struct P { const char *id; const char *name; const char *kind; int side; double x1, y1, x2, y2; };
    static const P table[] = {
        {"red_outpost",  "红·前哨控制点", "outpost", 0, 10.98, 11.40, 10.80, 7.50},
        {"red_base",     "红·基地控制点", "base",    0,  2.41,  7.50,  6.57, 7.50},
        {"blue_outpost", "蓝·前哨控制点", "outpost", 1, 17.02,  3.60, 17.20, 7.50},
        {"blue_base",    "蓝·基地控制点", "base",    1, 25.59,  7.50, 21.43, 7.50},
    };
    QVariantList out;
    for (const auto &p : table) {
        QVariantMap m;
        m["id"] = QString::fromUtf8(p.id);
        m["name"] = QString::fromUtf8(p.name);
        m["kind"] = QString::fromUtf8(p.kind);
        m["side"] = p.side;
        m["x"] = nx((p.x1 + p.x2) / 2.0);
        m["y"] = ny((p.y1 + p.y2) / 2.0);
        out.append(m);
    }
    return out;
}

/// 阵地：由两个增益点构成（前哨阵地=前哨站+中央高地，基地阵地=基地+堡垒）
/// 返回每个阵地的两个增益点圆（归一化坐标 + 半径，单位：米）
inline QVariantList controlZones()
{
    struct Z { const char *id; const char *name; const char *kind; int side;
               double x1, y1, r1, x2, y2, r2; };
    static const Z table[] = {
        {"red_outpost",  "红·前哨阵地", "outpost", 0, 10.98, 11.40, 1.6, 10.80, 7.50, 1.5},
        {"red_base",     "红·基地阵地", "base",    0,  2.41,  7.50, 1.5,  6.57, 7.50, 1.4},
        {"blue_outpost", "蓝·前哨阵地", "outpost", 1, 17.02,  3.60, 1.6, 17.20, 7.50, 1.5},
        {"blue_base",    "蓝·基地阵地", "base",    1, 25.59,  7.50, 1.5, 21.43, 7.50, 1.4},
    };
    QVariantList out;
    for (const auto &z : table) {
        QVariantMap m;
        m["id"] = QString::fromUtf8(z.id);
        m["name"] = QString::fromUtf8(z.name);
        m["kind"] = QString::fromUtf8(z.kind);
        m["side"] = z.side;
        m["p1x"] = nx(z.x1);
        m["p1y"] = ny(z.y1);
        m["p1r"] = z.r1;
        m["p2x"] = nx(z.x2);
        m["p2y"] = ny(z.y2);
        m["p2r"] = z.r2;
        out.append(m);
    }
    return out;
}

/// 增益点（9 类里挑对战术判断有用的 8 类，每类红蓝各一）
inline QVariantList buffPoints()
{
    struct B { const char *id; const char *name; const char *type; const char *access;
               int side; double x, y; double r; };
    static const B table[] = {
        {"red_base",      "基地增益点",       "base",      "single", 0,  2.41,  7.50, 1.5},
        {"red_outpost",   "前哨站增益点",     "outpost",   "single", 0, 10.98, 11.40, 1.6},
        {"red_central",   "中央高地增益点",   "central",   "both",   0, 10.80,  7.50, 1.5},
        {"red_supply",    "补给区增益点",     "supply",    "single", 0,  1.40, 13.00, 1.6},
        {"red_assembly",  "装配区增益点",     "assembly",  "single", 0, 13.34,  6.84, 1.2},
        {"red_highpoint", "制高点增益点",     "highpoint", "single", 0,  1.42,  2.82, 1.2},
        {"red_fortress",  "堡垒增益点",       "fortress",  "single", 0,  6.57,  7.50, 1.4},
        {"blue_base",     "基地增益点",       "base",      "single", 1, 25.59,  7.50, 1.5},
        {"blue_outpost",  "前哨站增益点",     "outpost",   "single", 1, 17.02,  3.60, 1.6},
        {"blue_central",  "中央高地增益点",   "central",   "both",   1, 17.20,  7.50, 1.5},
        {"blue_supply",   "补给区增益点",     "supply",    "single", 1, 26.60,  2.00, 1.6},
        {"blue_assembly", "装配区增益点",     "assembly",  "single", 1, 14.66,  8.16, 1.2},
        {"blue_highpoint","制高点增益点",     "highpoint", "single", 1, 26.58, 12.18, 1.2},
        {"blue_fortress", "堡垒增益点",       "fortress",  "single", 1, 21.43,  7.50, 1.4},
    };
    QVariantList out;
    for (const auto &b : table) {
        QVariantMap m;
        m["id"] = QString::fromUtf8(b.id);
        m["name"] = QString::fromUtf8(b.name);
        m["type"] = QString::fromUtf8(b.type);
        m["access"] = QString::fromUtf8(b.access);
        m["side"] = b.side;
        m["x"] = nx(b.x);
        m["y"] = ny(b.y);
        m["radius"] = b.r;
        out.append(m);
    }
    return out;
}

/// 禁区（表 7-4：补给/装配单方，基地/飞镖发射站双方）
inline QVariantList forbiddenZones()
{
    struct Z { const char *id; const char *name; const char *attr; int side;
               double x0, y0, x1, y1; const char *rule; };
    static const Z table[] = {
        {"red_dart",     "红方飞镖发射站禁区", "both",   0,  0.00,  0.00,  2.20, 1.60, "R64"},
        {"red_base",     "红方基地禁区",       "both",   0,  0.90,  6.20,  3.00, 8.80, "R56"},
        {"red_supply",   "红方补给禁区",       "single", 0,  0.00, 11.40,  3.00, 15.00, "R57"},
        {"red_assembly", "红方装配禁区",       "single", 0, 12.30,  5.90, 14.40, 7.80, "R57"},
        {"blue_dart",    "蓝方飞镖发射站禁区", "both",   1, 25.80, 13.40, 28.00, 15.00, "R64"},
        {"blue_base",    "蓝方基地禁区",       "both",   1, 25.00,  6.20, 27.10, 8.80, "R56"},
        {"blue_supply",  "蓝方补给禁区",       "single", 1, 25.00,  0.00, 28.00, 3.60, "R57"},
        {"blue_assembly","蓝方装配禁区",       "single", 1, 13.60,  7.20, 15.70, 9.10, "R57"},
    };
    QVariantList out;
    for (const auto &z : table) {
        QVariantMap m;
        m["id"] = QString::fromUtf8(z.id);
        m["name"] = QString::fromUtf8(z.name);
        m["attribute"] = QString::fromUtf8(z.attr);
        m["side"] = z.side;
        m["x0"] = nx(z.x0); m["y0"] = ny(z.y0);
        m["x1"] = nx(z.x1); m["y1"] = ny(z.y1);
        m["rule"] = QString::fromUtf8(z.rule);
        out.append(m);
    }
    return out;
}

} // namespace RM::Field2027

#endif // FIELDLAYOUT2027_H
