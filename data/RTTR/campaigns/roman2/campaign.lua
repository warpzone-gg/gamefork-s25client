---- Campaign lua version ------
function getRequiredLuaVersion()
    return 1
end

-- Roman Campaign II: a fan campaign by Berciq (maps, scripts, story and Polish texts), collected and fixed up by
-- Spikeone in github.com/Spikeone/RttR_Campaigns (Campaign_Berciq). The unfinished epilogue MISS220 (script only,
-- no map) is left out. s25coop only adds the chapter unlocks to each mission's final event.
rttr:RegisterTranslations(
{
    en =
    {
        name = 'Roman campaign II',
        shortDescription = 'Octavius returns home',
        longDescription = 'Diary of Octavius:\n\n\nAfter ten long years we are finally back in the empire!\nThe people want to settle here, they do not want to fight\nany more. But somewhere in the east someone must be\nwaiting for the emperor to come home...\n\n\nA fan campaign by Berciq: ten missions continuing\nthe Roman campaign.'
    },
    de =
    {
        name = 'Römische Kampagne II',
        shortDescription = 'Octavius kehrt heim',
        longDescription = 'Tagebuch des Octavius:\n\n\nNach zehn langen Jahren sind wir endlich zurück im Reich!\nDie Leute wollen sich hier niederlassen, sie wollen nicht\nmehr kämpfen. Doch irgendwo im Osten muss jemand auf\ndie Heimkehr des Kaisers warten...\n\n\nEine Fan-Kampagne von Berciq: zehn Missionen als\nFortsetzung der Römischen Kampagne.\nDie Missionstexte gibt es auf Englisch und Polnisch.'
    },
    pl =
    {
        name = 'Kampania Rzymian II',
        shortDescription = 'Powrót Oktawiusza',
        longDescription = 'Dziennik Oktawiusza:\n\n\nPo dziesięciu długich latach jesteśmy wreszcie z powrotem w imperium!\n\n\nDziesięć misji autorstwa Berciqa, kontynuacja Kampanii Rzymian.'
    },
})

campaign = {
    version = 1,
    uid = "roman2",
    author = "Berciq",
    name = _"name",
    shortDescription = _"shortDescription",
    longDescription = _"longDescription",
    image = "<RTTR_GAME>/GFX/PICS/SETUP805.LBM",
    maxHumanPlayers = 1,
    difficulty = "medium",
    mapFolder = "",
    luaFolder = "",
    maps = {"MISS210.WLD", "MISS211.WLD", "MISS212.WLD", "MISS213.WLD", "MISS214.WLD", "MISS215.WLD", "MISS216.WLD",
            "MISS217.WLD", "MISS218.WLD", "MISS219.WLD"},
    chaptersEnabled = {0},
}
