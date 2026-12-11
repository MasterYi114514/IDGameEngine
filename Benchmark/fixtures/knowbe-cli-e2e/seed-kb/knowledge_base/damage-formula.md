---
name: damage-formula
title: 伤害公式
summary: 基础伤害、防御减伤与暴击倍率的合成顺序
directory: combat
labels:
  - combat
  - damage
---

# 伤害公式

## 基础结算

最终伤害 = 攻击力 × 技能倍率 − 防御力 × 0.5。

## 取整规则

结果向下取整，最小值为 1。

## 依据

依据 raw/gdd/combat.md 的 4.2 节整理。
