/* What the stats' tooltips say (port/include/port/stat_tips.h): what the game's code does with each stat, in the words
   of its own menus. docs/PLAYER_MENU.md, "What the tooltips say", has where the code does it. */
#include "port/language.h"
#include "port/stat_tips.h"

typedef struct {
    const char *name;
    const char *text;
} StatTipText;

static const StatTipText tips_english[STAT_TIP_COUNT] = {
    [STAT_TIP_HP] = {"HP",
        "Your life: at 0 you die. Stamina raises the maximum most. A higher maximum also lets you carry "
        "more weight."},
    [STAT_TIP_MP] = {"MP",
        "Spent on your ring's magic. Magic raises the maximum most."},
    [STAT_TIP_TOTAL_WEIGHT] = {"Total weight",
        "All you carry, and your limit. Over it you are slow. At 10% over you are slower still and lose "
        "HP."},
    [STAT_TIP_STAMINA] = {"Stamina",
        "+4 max HP a point. Raises Slash attack, and Break and Pierce a little."},
    [STAT_TIP_VITALITY] = {"Vitality",
        "+2 max HP a point. Lowers Slash damage taken. Each 300 adds a light over the HP bar: one more "
        "melee attack in a row."},
    [STAT_TIP_STRENGTH] = {"Strength",
        "+2 max HP a point. The main stat for Break attack. Lowers Break damage taken."},
    [STAT_TIP_DEXTERITY] = {"Dexterity",
        "+2 max HP a point. The main stat for Pierce attack; raises Slash too. Lowers Pierce damage "
        "taken. The lights over the HP bar return faster."},
    [STAT_TIP_MAGIC] = {"Magic",
        "+4 max MP a point. Raises Element attack, and Solvent and Spirit a little."},
    [STAT_TIP_CONCENTRATION] = {"Concentration",
        "+2 max MP a point. The main stat for Spirit attack; raises Element too. Lowers Element damage "
        "taken. The lights under the MP bar return faster, and rings wear less."},
    [STAT_TIP_MENTALITY] = {"Mentality",
        "+2 max MP a point. The main stat for Solvent attack. Lowers Solvent damage taken. Hits give you "
        "ailments less often."},
    [STAT_TIP_MIND] = {"Mind",
        "+2 max MP a point. Lowers Spirit damage taken. Ailments from hits end sooner. Each 300 adds a "
        "light under the MP bar: one more spell in a row."},
    [STAT_TIP_SLASH] = {"Slash",
        "Physical attack, raised by Stamina and Dexterity. Only 30% of it counts in spells. Vitality "
        "lowers Slash damage taken."},
    [STAT_TIP_BREAK] = {"Break",
        "Physical attack, raised most by Strength. Only 30% of it counts in spells. Strength lowers "
        "Break damage taken."},
    [STAT_TIP_PIERCE] = {"Pierce",
        "Physical attack, raised most by Dexterity. Only 30% of it counts in spells. Dexterity lowers "
        "Pierce damage taken."},
    [STAT_TIP_ELEMENT] = {"Element",
        "Magic attack, raised by Magic and Concentration. Only 30% of it counts in weapon hits. "
        "Concentration lowers Element damage taken."},
    [STAT_TIP_SOLVENT] = {"Solvent",
        "Magic attack, raised most by Mentality. Only 30% of it counts in weapon hits. Mentality lowers "
        "Solvent damage taken."},
    [STAT_TIP_SPIRIT] = {"Spirit",
        "Magic attack, raised most by Concentration. Only 30% of it counts in weapon hits. Mind lowers "
        "Spirit damage taken."},
    [STAT_TIP_DURABILITY] = {"Durability",
        "What is left, of its full value. A worn piece is weaker, and at 0 it breaks and comes off. "
        "Repairs cost HP: twice as much once it is broken."},
    [STAT_TIP_WEIGHT] = {"Weight",
        "What one of these weighs. All you carry counts toward Total weight, worn or not. Heavy melee "
        "weapons give fewer attacks in a row."},
};

/* (the names as the game's labels have them: a sign and the English name; the font has no sign for Total weight's) */
static const StatTipText tips_japanese[STAT_TIP_COUNT] = {
    [STAT_TIP_HP] = {"HP",
        "生命力。0になると死ぬ。最大値は身で最も大きく上がる。最大値が高いほど、多くの重量を持て"
        "る。"},
    [STAT_TIP_MP] = {"MP",
        "指輪の魔法で消費する。最大値は気で最も大きく上がる。"},
    [STAT_TIP_TOTAL_WEIGHT] = {"Total weight",
        "持ち物すべての重さと、その限界。限界より重いと動きが鈍くなる。1割重いとさらに鈍くなり、"
        "HPが減っていく。"},
    [STAT_TIP_STAMINA] = {"身 Stamina",
        "1につき最大HP+4。断の攻撃力を上げ、砕と貫も少し上げる。"},
    [STAT_TIP_VITALITY] = {"地 Vitality",
        "1につき最大HP+2。受ける断のダメージを減らす。300ごとにHPの上の光が1つ増え、続"
        "けて攻撃できる回数が1回増える。"},
    [STAT_TIP_STRENGTH] = {"甲 Strength",
        "1につき最大HP+2。砕の攻撃力を最も大きく上げる。受ける砕のダメージを減らす。"},
    [STAT_TIP_DEXTERITY] = {"閃 Dexterity",
        "1につき最大HP+2。貫の攻撃力を最も大きく上げ、断も上げる。受ける貫のダメージを減らす"
        "。HPの上の光が早く戻る。"},
    [STAT_TIP_MAGIC] = {"気 Magic",
        "1につき最大MP+4。粒の攻撃力を上げ、溶と霊も少し上げる。"},
    [STAT_TIP_CONCENTRATION] = {"詠 Concentration",
        "1につき最大MP+2。霊の攻撃力を最も大きく上げ、粒も上げる。受ける粒のダメージを減らす"
        "。MPの下の光が早く戻り、指輪の耐久が減りにくくなる。"},
    [STAT_TIP_MENTALITY] = {"陣 Mentality",
        "1につき最大MP+2。溶の攻撃力を最も大きく上げる。受ける溶のダメージを減らす。攻撃を受"
        "けて状態異常になりにくくなる。"},
    [STAT_TIP_MIND] = {"浄 Mind",
        "1につき最大MP+2。受ける霊のダメージを減らす。攻撃で受けた状態異常が早く治る。300"
        "ごとにMPの下の光が1つ増え、続けて使える魔法が1回増える。"},
    [STAT_TIP_SLASH] = {"断 Slash",
        "物理の攻撃力。身と閃で上がる。武器ではすべて、魔法では3割が効く。受ける断のダメージは地"
        "で減る。"},
    [STAT_TIP_BREAK] = {"砕 Break",
        "物理の攻撃力。甲で最も大きく上がる。武器ではすべて、魔法では3割が効く。受ける砕のダメー"
        "ジは甲で減る。"},
    [STAT_TIP_PIERCE] = {"貫 Pierce",
        "物理の攻撃力。閃で最も大きく上がる。武器ではすべて、魔法では3割が効く。受ける貫のダメー"
        "ジは閃で減る。"},
    [STAT_TIP_ELEMENT] = {"粒 Element",
        "魔法の攻撃力。気と詠で上がる。魔法ではすべて、武器では3割が効く。受ける粒のダメージは詠"
        "で減る。"},
    [STAT_TIP_SOLVENT] = {"溶 Solvent",
        "魔法の攻撃力。陣で最も大きく上がる。魔法ではすべて、武器では3割が効く。受ける溶のダメー"
        "ジは陣で減る。"},
    [STAT_TIP_SPIRIT] = {"霊 Spirit",
        "魔法の攻撃力。詠で最も大きく上がる。魔法ではすべて、武器では3割が効く。受ける霊のダメー"
        "ジは浄で減る。"},
    [STAT_TIP_DURABILITY] = {"耐 Durability",
        "残りの耐久と、その最大値。減るほど性能が落ち、0になると壊れて外れる。修理にはHPを使い"
        "、壊れたものは2回分かかる。"},
    [STAT_TIP_WEIGHT] = {"重量 Weight",
        "1つの重さ。持ち物は、装備していなくても、すべてTotal weightに入る。重い近接"
        "武器ほど、続けて攻撃できる回数が少ない。"},
};

const char *port_stat_tips_name(PortStatTip stat) {
    return (port_english() ? tips_english : tips_japanese)[stat].name;
}

const char *port_stat_tips_text(PortStatTip stat) {
    return (port_english() ? tips_english : tips_japanese)[stat].text;
}
