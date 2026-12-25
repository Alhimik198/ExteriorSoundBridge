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
	};

	// Any thread. Set once, before anything is drawn.
	[[nodiscard]] const Phrases& Now();
	void                         Use(std::string_view a_language);
}
