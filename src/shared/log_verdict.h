#pragma once

// What a report says in its first lines: the kind of problem, its likely cause in one sentence, how sure that is, and
// what to try or ask next. A table of rules over the log (docs/runtime/host/gamemenu.md, "The verdict"); a rule only
// says what its lines prove. Text in, text out, the same file in Arkeyan Launcher (src/shared/log_verdict.*).
#include "log_text.h"
#include <string>
#include <vector>

namespace logtext
{
    enum class Kind
    {
        Crash,
        Slowness,
        Picture,
        Portal,
        Online,
        Install,
        Sound,
        Controls,
        Nothing, // nothing technical: a bug of the game or its picture
        Elsewhere // this text does not hold the moment: a part of a log, a run that ended at the title
    };
    enum class Sureness
    {
        Sure,
        Likely,
        NotKnown
    };
    struct Verdict
    {
        const char* rule = ""; // its name in the table: "slow-processor"
        Kind kind = Kind::Nothing;
        Sureness sure = Sureness::NotKnown;
        std::string cause, next; // next: for who reads a report (tools/read_log.cpp), never in it
    };

    // Every rule that holds, the one to read first in front; never empty.
    std::vector<Verdict> Verdicts(const std::string& log, const About& about);

    // Summary's first lines: "Description", what else holds, and the moment a player reported from the game.
    std::string VerdictRows(const std::string& log, const About& about);

    // `summary` with the crash of the run before (`earlier`: its log): in front, unless the player reported from the
    // game, about what they were seeing. As it was when that run did not crash.
    std::string WithEarlierRun(const std::string& summary, const std::string& earlier);

    // How a log without an end is told: only the versions that write one can say that it is missing.
    std::string WithoutEnd(const std::string& log);
}
