// Сгенерировано Tools/CharGen/gen_bark_header.py из barks_lines.py — не править руками.
#pragma once

#include "CoreMinimal.h"

enum class ETWBark : uint8 { Select, Move, Attack, Spotted, Ghouls, Suppressed, Comrade, Turning, Heal, ChatterA, ChatterB, Wounded, Thanks, MedicGo, Finish, Eaten, Gas, GasChoke, GrenadeOut, GrenadeWarn, Build, WhistleHold, WhistleRun, WhistleAim, Charge, Fuse, Loot, Trap, MGReady, BannerUp, Spot, Reload, Rally, Insult, OfficerDown, OfficerEaten, Named, Num };

struct FTWBarkLine
{
	const TCHAR* Key;      // звук V_<Key>_d / V_<Key>_n
	ETWBark Situation;
	int32 Faction;         // 0 — любая, 1 — «Отпуск короля», 2 — «Декрет королевы»
	const TCHAR* Subtitle;
	int32 Who;             // 0 — любой, 1 — только офицер, 2 — кроме офицера
};

inline const FTWBarkLine GTWBarkLines[] =
{
	{ TEXT("sel0"), ETWBark::Select, 1, TEXT("Слушаю."), 0 },
	{ TEXT("sel1"), ETWBark::Select, 1, TEXT("Да, господин офицер."), 2 },
	{ TEXT("sel2"), ETWBark::Select, 0, TEXT("Жду приказа."), 0 },
	{ TEXT("sel3"), ETWBark::Select, 1, TEXT("За короля."), 0 },
	{ TEXT("sel4"), ETWBark::Select, 2, TEXT("Во славу королевы."), 0 },
	{ TEXT("sel5"), ETWBark::Select, 2, TEXT("Да, командир."), 0 },
	{ TEXT("sel6"), ETWBark::Select, 2, TEXT("Слушаю и повинуюсь."), 0 },
	{ TEXT("mov0"), ETWBark::Move, 0, TEXT("Выдвигаюсь."), 0 },
	{ TEXT("mov1"), ETWBark::Move, 0, TEXT("Понял, иду."), 0 },
	{ TEXT("mov2"), ETWBark::Move, 0, TEXT("Так точно."), 0 },
	{ TEXT("mov3"), ETWBark::Move, 0, TEXT("Есть."), 0 },
	{ TEXT("atk0"), ETWBark::Attack, 0, TEXT("Огонь!"), 0 },
	{ TEXT("atk1"), ETWBark::Attack, 0, TEXT("Бей их!"), 0 },
	{ TEXT("atk2"), ETWBark::Attack, 1, TEXT("За короля, вперёд!"), 0 },
	{ TEXT("atk3"), ETWBark::Attack, 2, TEXT("За королеву!"), 0 },
	{ TEXT("spt0"), ETWBark::Spotted, 0, TEXT("Контакт! Впереди!"), 0 },
	{ TEXT("spt1"), ETWBark::Spotted, 0, TEXT("Ты слышал это?.. Там враг!"), 2 },
	{ TEXT("spt2"), ETWBark::Spotted, 0, TEXT("Враг на подходе!"), 0 },
	{ TEXT("gho0"), ETWBark::Ghouls, 2, TEXT("Безбожные твари! За королеву — искореним эту мерзость!"), 0 },
	{ TEXT("gho1"), ETWBark::Ghouls, 2, TEXT("Нечисть! Огонь!"), 0 },
	{ TEXT("gho2"), ETWBark::Ghouls, 1, TEXT("Это не люди… Огонь!"), 2 },
	{ TEXT("gho3"), ETWBark::Ghouls, 1, TEXT("Гули! Держать строй!"), 0 },
	{ TEXT("sup0"), ETWBark::Suppressed, 0, TEXT("Ложись!"), 0 },
	{ TEXT("sup1"), ETWBark::Suppressed, 0, TEXT("Прижали!"), 2 },
	{ TEXT("sup2"), ETWBark::Suppressed, 0, TEXT("Голову не поднимать!"), 0 },
	{ TEXT("com0"), ETWBark::Comrade, 0, TEXT("Нет!.."), 0 },
	{ TEXT("com1"), ETWBark::Comrade, 0, TEXT("Его убили!"), 0 },
	{ TEXT("com2"), ETWBark::Comrade, 0, TEXT("Брат!.."), 0 },
	{ TEXT("tur0"), ETWBark::Turning, 0, TEXT("Он обращается! Отойдите от него!"), 0 },
	{ TEXT("hea0"), ETWBark::Heal, 0, TEXT("Держись, сейчас перевяжу."), 0 },
	{ TEXT("hea1"), ETWBark::Heal, 0, TEXT("Не дёргайся. Жить будешь."), 0 },
	{ TEXT("cha0"), ETWBark::ChatterA, 0, TEXT("Мы вернёмся домой?"), 2 },
	{ TEXT("chb0"), ETWBark::ChatterB, 1, TEXT("Нет. Мы должны отдать долг нашему королю."), 0 },
	{ TEXT("chc0"), ETWBark::ChatterB, 2, TEXT("Нет. Мы должны исполнить Декрет королевы."), 0 },
	{ TEXT("cha1"), ETWBark::ChatterA, 0, TEXT("Сколько мы здесь торчим?"), 2 },
	{ TEXT("chb1"), ETWBark::ChatterB, 0, TEXT("Не считай. Считай патроны."), 0 },
	{ TEXT("cha2"), ETWBark::ChatterA, 0, TEXT("Бог видит нас здесь?"), 2 },
	{ TEXT("chb2"), ETWBark::ChatterB, 0, TEXT("Здесь его нет."), 0 },
	{ TEXT("cha3"), ETWBark::ChatterA, 0, TEXT("Ты слышишь? Будто кто-то зовёт…"), 2 },
	{ TEXT("chb3"), ETWBark::ChatterB, 0, TEXT("Не слушай. Это шахта."), 0 },
	{ TEXT("sof0"), ETWBark::Select, 0, TEXT("Слушаю, командир."), 1 },
	{ TEXT("spo0"), ETWBark::Spotted, 0, TEXT("Противник впереди! Стрелки — к бою!"), 1 },
	{ TEXT("spo1"), ETWBark::Spotted, 0, TEXT("Вижу врага! Огонь по моей команде!"), 1 },
	{ TEXT("gof0"), ETWBark::Ghouls, 0, TEXT("Гули! Без паники — бить залпом!"), 1 },
	{ TEXT("suo0"), ETWBark::Suppressed, 0, TEXT("Всем укрыться! Не высовываться!"), 1 },
	{ TEXT("wno0"), ETWBark::Wounded, 0, TEXT("Задело… Санитара сюда!"), 1 },
	{ TEXT("wnd0"), ETWBark::Wounded, 0, TEXT("Санитар!"), 0 },
	{ TEXT("wnd1"), ETWBark::Wounded, 0, TEXT("Я ранен! Помогите!"), 0 },
	{ TEXT("wnd2"), ETWBark::Wounded, 0, TEXT("Мама…"), 2 },
	{ TEXT("wnd3"), ETWBark::Wounded, 0, TEXT("Не бросайте меня!"), 2 },
	{ TEXT("wnd4"), ETWBark::Wounded, 0, TEXT("Не могу… встать…"), 0 },
	{ TEXT("wnd5"), ETWBark::Wounded, 1, TEXT("Король… я не смог…"), 0 },
	{ TEXT("wnd6"), ETWBark::Wounded, 2, TEXT("Королева… я не смог…"), 0 },
	{ TEXT("thx0"), ETWBark::Thanks, 0, TEXT("Спасибо, брат."), 0 },
	{ TEXT("thx1"), ETWBark::Thanks, 0, TEXT("Ещё повоюем."), 0 },
	{ TEXT("thx2"), ETWBark::Thanks, 0, TEXT("Жив… кажется, жив."), 0 },
	{ TEXT("med0"), ETWBark::MedicGo, 0, TEXT("Держись! Иду!"), 0 },
	{ TEXT("med1"), ETWBark::MedicGo, 0, TEXT("Санитар идёт!"), 0 },
	{ TEXT("fin0"), ETWBark::Finish, 0, TEXT("Не мучайся."), 0 },
	{ TEXT("fin1"), ETWBark::Finish, 1, TEXT("Во имя короля."), 0 },
	{ TEXT("fin2"), ETWBark::Finish, 2, TEXT("Королева милосердна. Я — нет."), 0 },
	{ TEXT("eat0"), ETWBark::Eaten, 0, TEXT("Его жрут! Огонь по твари!"), 0 },
	{ TEXT("eat1"), ETWBark::Eaten, 0, TEXT("Гоните тварь от него!"), 0 },
	{ TEXT("gas0"), ETWBark::Gas, 0, TEXT("Газы!"), 0 },
	{ TEXT("gas1"), ETWBark::Gas, 0, TEXT("Газ! Маски!"), 0 },
	{ TEXT("gas2"), ETWBark::Gas, 0, TEXT("Противогазы надеть!"), 0 },
	{ TEXT("gas3"), ETWBark::Gas, 0, TEXT("Маски, быстро!"), 0 },
	{ TEXT("chk0"), ETWBark::GasChoke, 0, TEXT("Не могу… дышать…"), 0 },
	{ TEXT("chk1"), ETWBark::GasChoke, 0, TEXT("Горло… жжёт…"), 0 },
	{ TEXT("gro0"), ETWBark::GrenadeOut, 0, TEXT("Граната пошла!"), 0 },
	{ TEXT("gro1"), ETWBark::GrenadeOut, 0, TEXT("Лови гостинец!"), 0 },
	{ TEXT("gro2"), ETWBark::GrenadeOut, 1, TEXT("Получай! За короля!"), 0 },
	{ TEXT("gro3"), ETWBark::GrenadeOut, 2, TEXT("Держи подарок от королевы!"), 0 },
	{ TEXT("grw0"), ETWBark::GrenadeWarn, 0, TEXT("Граната!"), 0 },
	{ TEXT("grw1"), ETWBark::GrenadeWarn, 0, TEXT("Граната! Ложись!"), 0 },
	{ TEXT("grw2"), ETWBark::GrenadeWarn, 0, TEXT("В укрытие!"), 0 },
	{ TEXT("grw3"), ETWBark::GrenadeWarn, 0, TEXT("Берегись, граната!"), 0 },
	{ TEXT("bld0"), ETWBark::Build, 0, TEXT("Окапываюсь."), 0 },
	{ TEXT("bld1"), ETWBark::Build, 0, TEXT("Ставлю мешки."), 0 },
	{ TEXT("bld2"), ETWBark::Build, 0, TEXT("Сейчас огородим."), 0 },
	{ TEXT("whh0"), ETWBark::WhistleHold, 0, TEXT("Стоять насмерть! Держать строй!"), 0 },
	{ TEXT("whh1"), ETWBark::WhistleHold, 0, TEXT("Не паниковать! Держать строй!"), 0 },
	{ TEXT("whr0"), ETWBark::WhistleRun, 0, TEXT("Бегом! Не отставать!"), 0 },
	{ TEXT("whr1"), ETWBark::WhistleRun, 0, TEXT("Живее, живее! Вперёд!"), 0 },
	{ TEXT("wha0"), ETWBark::WhistleAim, 0, TEXT("Целься лучше! В голову!"), 0 },
	{ TEXT("wha1"), ETWBark::WhistleAim, 0, TEXT("Не тратить патроны! Прицельно!"), 0 },
	{ TEXT("chg0"), ETWBark::Charge, 0, TEXT("Ура-а! За мной!"), 0 },
	{ TEXT("chg1"), ETWBark::Charge, 1, TEXT("За короля! Вперёд!"), 0 },
	{ TEXT("chg2"), ETWBark::Charge, 2, TEXT("За королеву! Руби!"), 0 },
	{ TEXT("fus0"), ETWBark::Fuse, 0, TEXT("Фитиль горит! Все назад!"), 0 },
	{ TEXT("fus1"), ETWBark::Fuse, 0, TEXT("Сейчас рванёт! Ложись!"), 0 },
	{ TEXT("lot0"), ETWBark::Loot, 0, TEXT("Есть припасы!"), 0 },
	{ TEXT("lot1"), ETWBark::Loot, 0, TEXT("Глянь-ка, гранаты!"), 0 },
	{ TEXT("trp0"), ETWBark::Trap, 0, TEXT("Капкан готов."), 0 },
	{ TEXT("trp1"), ETWBark::Trap, 0, TEXT("Пусть сунутся."), 0 },
	{ TEXT("mgr0"), ETWBark::MGReady, 0, TEXT("Пулемёт к бою!"), 0 },
	{ TEXT("mgr1"), ETWBark::MGReady, 0, TEXT("Занимаю пулемёт!"), 0 },
	{ TEXT("ban0"), ETWBark::BannerUp, 0, TEXT("Знамя здесь! Держимся!"), 0 },
	{ TEXT("ban1"), ETWBark::BannerUp, 1, TEXT("Знамя короля стоит!"), 0 },
	{ TEXT("ban2"), ETWBark::BannerUp, 2, TEXT("Знамя королевы! Ни шагу назад!"), 0 },
	{ TEXT("bin0"), ETWBark::Spot, 0, TEXT("Вижу их. Отметил."), 0 },
	{ TEXT("bin1"), ETWBark::Spot, 0, TEXT("Цели помечены. Огонь по моей команде."), 0 },
	{ TEXT("rld0"), ETWBark::Reload, 0, TEXT("Перезаряжаю!"), 0 },
	{ TEXT("rld1"), ETWBark::Reload, 0, TEXT("Прикройте! Перезарядка!"), 0 },
	{ TEXT("rld2"), ETWBark::Reload, 0, TEXT("Пустой! Меняю обойму!"), 0 },
	{ TEXT("ral0"), ETWBark::Rally, 0, TEXT("Не паниковать! Держать позицию!"), 0 },
	{ TEXT("ral1"), ETWBark::Rally, 0, TEXT("Спокойно, ребята! Сомкнуть ряды!"), 0 },
	{ TEXT("ral2"), ETWBark::Rally, 1, TEXT("Король помнит каждого! Держаться!"), 0 },
	{ TEXT("ral3"), ETWBark::Rally, 2, TEXT("Королева с нами! Ни шагу назад!"), 0 },
	{ TEXT("ins0"), ETWBark::Insult, 2, TEXT("Еретики!"), 0 },
	{ TEXT("ins1"), ETWBark::Insult, 2, TEXT("Смерть еретикам!"), 0 },
	{ TEXT("ins2"), ETWBark::Insult, 2, TEXT("Безбожники! Огонь!"), 0 },
	{ TEXT("ins3"), ETWBark::Insult, 2, TEXT("Ни одного безбожника живым!"), 0 },
	{ TEXT("ins4"), ETWBark::Insult, 2, TEXT("Еретики в тоннеле! Очистить!"), 0 },
	{ TEXT("ins5"), ETWBark::Insult, 1, TEXT("Святоши лезут!"), 0 },
	{ TEXT("ins6"), ETWBark::Insult, 1, TEXT("Фанатики! Огонь!"), 0 },
	{ TEXT("ins7"), ETWBark::Insult, 1, TEXT("Бей святош!"), 0 },
	{ TEXT("ins8"), ETWBark::Insult, 1, TEXT("Опять эти фанатики со своей королевой!"), 0 },
	{ TEXT("ins9"), ETWBark::Insult, 1, TEXT("Святоши! Держать строй!"), 0 },
	{ TEXT("ofd0"), ETWBark::OfficerDown, 0, TEXT("Командира убили!"), 0 },
	{ TEXT("ofd1"), ETWBark::OfficerDown, 0, TEXT("Командир!.. Нет!.."), 0 },
	{ TEXT("ofe0"), ETWBark::OfficerEaten, 0, TEXT("Эта тварь сожрала командира!"), 0 },
	{ TEXT("ofe1"), ETWBark::OfficerEaten, 0, TEXT("Они рвут командира! Боже!.."), 0 },
};

/** Болтовня: на вопрос A — ответы (подходящий по фракции выбирается случайно). */
struct FTWBarkPair { const TCHAR* A; const TCHAR* B[2]; };
inline const FTWBarkPair GTWBarkPairs[] =
{
	{ TEXT("cha0"), { TEXT("chb0"), TEXT("chc0") } },
	{ TEXT("cha1"), { TEXT("chb1"), nullptr } },
	{ TEXT("cha2"), { TEXT("chb2"), nullptr } },
	{ TEXT("cha3"), { TEXT("chb3"), nullptr } },
};

constexpr int32 GTWHauntCount = 8;   // H_0..H_7 — далёкие голоса и шёпот шахты

/** Имена бойцов: [фракция 0 — «Отпуск короля», 1 — «Декрет королевы»][индекс] — именительный и винительный падеж. */
constexpr int32 GTWNameCount = 8;
inline const TCHAR* GTWNameNom[2][GTWNameCount] =
{
	{ TEXT("Иван"), TEXT("Пётр"), TEXT("Николай"), TEXT("Фёдор"), TEXT("Степан"), TEXT("Григорий"), TEXT("Яков"), TEXT("Тимофей") },
	{ TEXT("Алексей"), TEXT("Михаил"), TEXT("Андрей"), TEXT("Василий"), TEXT("Сергей"), TEXT("Матвей"), TEXT("Илья"), TEXT("Захар") },
};
inline const TCHAR* GTWNameAcc[2][GTWNameCount] =
{
	{ TEXT("Ивана"), TEXT("Петра"), TEXT("Николая"), TEXT("Фёдора"), TEXT("Степана"), TEXT("Григория"), TEXT("Якова"), TEXT("Тимофея") },
	{ TEXT("Алексея"), TEXT("Михаила"), TEXT("Андрея"), TEXT("Василия"), TEXT("Сергея"), TEXT("Матвея"), TEXT("Илью"), TEXT("Захара") },
};
/** Реплики «по имени»: метка в ключе звука, винительный ли падеж, формат субтитра (%s — имя). */
struct FTWNamedLine { TCHAR Tag; bool bAcc; const TCHAR* Format; };
inline const FTWNamedLine GTWNamedLines[] =
{
	{ TEXT('a'), true, TEXT("Они убили %s!") },
	{ TEXT('b'), false, TEXT("%s!.. Нет!..") },
};
