#pragma once

// Every word the plugin shows to the player. English is what it speaks; the INI key sLanguage
// turns on another. The log is always English.
namespace ESB::Text
{
	struct Phrases
	{
		const char* pageSound;
		const char* pageState;

		// The sound page
		const char* heard;
		const char* heardTip;
		const char* freezeNote;
		const char* groupVolume;
		const char* street;
		const char* streetTip;
		const char* room;
		const char* roomTip;
		const char* steps;
		const char* stepsTip;
		const char* speech;
		const char* work;
		const char* workTip;
		const char* ambience;
		const char* weather;
		const char* groupWall;
		const char* muffle;
		const char* muffleTip;
		const char* reverb;
		const char* reverbTip;
		const char* reset;

		// The state page
		const char* rowMode;
		const char* rowBehind;
		const char* rowMuffled;
		const char* rowCrowd;
		const char* rowSteps;
		const char* rowLines;
		const char* rowTalks;
		const char* rowCost;
		const char* groupLastSounds;
		const char* columnSound;
		const char* columnOwner;
		const char* columnDistance;

		// What the state says
		const char* modeOff;
		const char* modeLoader;
		const char* modeListening;
		const char* nothing;
		const char* alive;
		const char* loading;
		const char* streetKept;
		const char* streetAlive;
		const char* streetLoading;
		const char* aSpeech;
		const char* groupLanguage;

		// Everything that used to live in the INI alone. Appended here, and at the end of both
		// tables below, because these are filled in field order.
		const char* groupDistance;
		const char* streetReach, *streetReachTip;
		const char* doorNear, *doorNearTip;
		const char* doorFar;
		const char* doorFarPart, *doorFarPartTip;
		const char* roomHalf;
		const char* ownerRadius;
		const char* talkDistance;
		const char* groupCurves;
		const char* muffleCurve, *muffleCurveTip;
		const char* loudCurve;
		const char* reverbAll;
		const char* groupStreet;
		const char* loaderOn, *loaderOnTip;
		const char* reviveActors;
		const char* stepHavok;
		const char* animateObjects;
		const char* footing;
		const char* enterDelay;
		const char* roomsOn, *roomsOnTip;
		const char* roomDistance;
		const char* remapOn, *remapOnTip;
		const char* weatherInSkyDome, *weatherInSkyDomeTip;
		const char* groupProbe;
		const char* logSounds;
		const char* maxSoundLines;
		const char* reportSeconds;
		const char* probeFilter, *probeFilterTip;
		const char* nextDoorNote;
	};

	inline constexpr Phrases kEnglish{
		"Sound",
		"State",

		"Hear what is behind the door",
		"Turn it off and on: what falls silent is what came through the door",
		"If the menu stops the game (FreezeTime), no new footsteps or lines arrive while it is open: listen with it closed.",
		"Volume",
		"All of the street",
		"While you are indoors: everything but the weather",
		"The room from the street",
		"While you are outdoors: the same for the room behind the door",
		"Footsteps and hits",
		"Footsteps of people and animals, weapon hits. Above 1 because the game itself plays NPCs' footsteps very quietly",
		"Speech",
		"Work and animals",
		"Doors too, and everything the other rows don't cover",
		"Fire and water",
		"Weather",
		"Wall",
		"Muffling, Hz",
		"The wall lets through what is below this: lower is duller. The weather is not muffled",
		"Room echo",
		"How much of this room's echo each kind of the street's sounds is given",
		"Back to the values in the INI",

		"Mode",
		"Behind the door",
		"Sounds behind the wall now",
		"NPCs with a model / awake / walked",
		"Footsteps and hits, made / asked",
		"Lines",
		"Talks, near / all",
		"Cost, ms a frame",
		"The last sounds from behind the door",
		"Sound",
		"Whose",
		"Distance / reach",

		"off",
		"its own loader",
		"listening only",
		"nothing",
		": alive",
		": loading",
		"the street, kept by another mod",
		"the street: alive",
		"the street: loading",
		"speech",
		"Language",

		"Distance and the door",
		"How far the street carries", "Full volume at the door, nothing at all this far from it. A sound that carries further by itself keeps its own reach",
		"In the doorway up to", "Nearer to the door than this, the street is at full volume",
		"Quiet by",
		"What is left of it", "How much of the street still reaches you at the far end of the room. 1 turns the fade off",
		"Half a room",
		"A sound is someone's within",
		"They talk to each other within",
		"Curves",
		"Muffling by distance", "Points of 'distance:part', parted by commas, the part a multiplier of the wall above. Empty is the same muffling everywhere. Example: 0:1.0, 1500:0.7, 4000:0.45",
		"Loudness by distance",
		"All of the echo",
		"The street itself",
		"Load the street *", "Off next to another mod that loads it already (Open World and the like)",
		"Wake its people",
		"Its physics",
		"Its mills and fires",
		"Look for ground under them within",
		"Load it after",
		"Rooms heard from the street *", "The other way round: the room behind the nearest door, heard outdoors",
		"Load a room within",
		"Move its sounds to the door", "Off: every sound stays where it truly is, which indoors is across the wall",
		"Weather under a sky dome", "An interior that shows the real sky plays the weather itself. One that shows a dome only plays nothing, so ours plays there",
		"The log",
		"Write the sounds down",
		"Sounds a report",
		"A report every",
		"Watch XAudio2's filters *", "Patches the voices' function table: a probe, not for everyday play. It answered its question in 0.5.2",
		"Marked * : takes hold at the next door you go through.",
	};

	inline constexpr Phrases kRussian{
		"Звук",
		"Состояние",

		"Слышать, что за дверью",
		"Выключи и включи: что пропало, то и доносилось из-за двери",
		"Если меню останавливает игру (FreezeTime), новых шагов и реплик при открытом меню нет: слушай, закрыв его.",
		"Громкость",
		"Вся улица",
		"Когда ты в доме: всё, кроме погоды",
		"Дом с улицы",
		"Когда ты на улице: то же для дома за дверью",
		"Шаги и удары",
		"Шаги NPC и животных, удары оружия. Больше 1: игра сама делает шаги NPC очень тихими",
		"Речь",
		"Работа и животные",
		"И двери, и всё, что не попало в другие строки",
		"Огонь и вода",
		"Погода",
		"Стена",
		"Глухость, Гц",
		"Стена пропускает звуки ниже этой частоты: меньше значит глуше. На погоду не действует",
		"Эхо комнаты",
		"Сколько эха этой комнаты получает каждый вид уличных звуков",
		"Вернуть значения из INI",

		"Режим",
		"За дверью",
		"Звуков за стеной сейчас",
		"NPC с моделью / активны / шли",
		"Шаги и удары, звук / всего",
		"Реплик",
		"Разговоры, рядом / всего",
		"Нагрузка, мс на кадр",
		"Последние звуки из-за двери",
		"Звук",
		"Чей",
		"Расстояние / предел",

		"выключен",
		"свой загрузчик",
		"только прослушивание",
		"ничего",
		": живёт",
		": загружается",
		"улица, её держит другой мод",
		"улица: живёт",
		"улица: загружается",
		"речь",
		"Язык",

		"Расстояние и дверь",
		"Докуда доносится улица", "В дверях полная громкость, на этом расстоянии не слышно вовсе. Звук, который сам достаёт дальше, сохраняет свою дальность",
		"В проёме до", "Ближе этого к двери улица звучит в полную силу",
		"Тихо к",
		"Что остаётся", "Сколько улицы доходит до дальней стены комнаты. Единица выключает затухание",
		"Половина комнаты",
		"Звук считается чьим-то в пределах",
		"Говорят друг с другом в пределах",
		"Кривые",
		"Глухость по расстоянию", "Точки «расстояние:доля» через запятую, доля — множитель стены выше. Пусто — одинаковая глухость везде. Пример: 0:1.0, 1500:0.7, 4000:0.45",
		"Громкость по расстоянию",
		"Всё эхо разом",
		"Сама улица",
		"Грузить улицу *", "Выключите рядом с другим модом, который грузит её сам (Open World и подобные)",
		"Будить её людей",
		"Её физика",
		"Её мельницы и костры",
		"Искать землю под ними в пределах",
		"Грузить через",
		"Комнаты слышно с улицы *", "Наоборот: комната за ближайшей дверью, слышная снаружи",
		"Грузить комнату в пределах",
		"Переносить её звуки к двери", "Выключено: каждый звук остаётся там, где он на самом деле, то есть в помещении — за стеной",
		"Погода под куполом неба", "Интерьер с настоящим небом играет погоду сам. Интерьер с одним куполом не играет ничего, поэтому там играет наша",
		"Лог",
		"Записывать звуки",
		"Звуков в отчёте",
		"Отчёт каждые",
		"Следить за фильтрами XAudio2 *", "Подменяет таблицу функций голосов: проба, не для обычной игры. Свой вопрос она закрыла в 0.5.2",
		"Со звёздочкой: вступит в силу у следующей двери.",
	};

	// Any thread. Set once, before anything is drawn.
	[[nodiscard]] const Phrases& Now();
	void                         Use(std::string_view a_language);
}
