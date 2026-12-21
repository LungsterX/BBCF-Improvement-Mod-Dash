#include "FrameAdvantage.h"

#include "Game/CharData.h"
#include "Core/interfaces.h"
#include "Game/gamestates.h"

PlayersInteractionState playersInteraction;
PlayerExtendedData player1;
PlayerExtendedData player2;

// One frame of one advantage count. Returns true on the frame an exchange ends.
static bool stepAdvantage(bool isIdle1, bool isIdle2, bool& started, int& timer, int& result)
{
    if (!isIdle1 && !isIdle2)
    {
        started = true;
        timer = 0;
    }
    if (!started)
        return false;

    bool ended = false;
    if (isIdle1 && isIdle2)
    {
        started = false;
        result = timer;
        ended = true;
    }
    if (!isIdle1)
    {
        timer -= 1;
    }
    if (!isIdle2)
    {
        timer += 1;
    }
    return ended;
}

void getFrameAdvantage(const PlayerExtendedData& player1, const PlayerExtendedData& player2)
{
    PlayersInteractionState& state = playersInteraction;

    // Stagger recovery counted as idle. It can never end later than the normal count below.
    stepAdvantage(player1.isIdle(true), player2.isIdle(true),
        state.staggerStarted, state.staggerTimer, state.staggerResult);

    if (stepAdvantage(player1.isIdle(false), player2.isIdle(false),
        state.started, state.timer, state.frameAdvantageToDisplay))
    {
        state.staggerAdvantageToDisplay = state.staggerResult;
    }
}

void computeGaps(const PlayerExtendedData& player, int& gapCounter, int& gapResult)
{
    playersInteraction.inBlockstring = player.isBlocking() || player.isInHitstun();

    if (playersInteraction.inBlockstring)
    {
        if (gapCounter > 0 && gapCounter <= 30)
        {
            gapResult = gapCounter;
        }
        gapCounter = 0; //resets everytime you are in block or hit stun
    }
    else if (!playersInteraction.inBlockstring)
    {
        ++gapCounter;
        gapResult = -1;
    }
}

bool hasWorldTimeMoved()
{
    if (playersInteraction.prevFrameCount < *g_gameVals.pFrameCount)
    {
        playersInteraction.prevFrameCount = *g_gameVals.pFrameCount;
        return true;
    }

    playersInteraction.prevFrameCount = *g_gameVals.pFrameCount;
    return false;
}

void computeFramedataInteractions()
{
    // isInMatch, not isInMatch: without the call this tested the address of the function,
    // which is never null, so the whole gate was dead and this never returned early.
    if (!isInMatch() && !(*g_gameVals.pGameMode == GameMode_Training || *g_gameVals.pGameMode == GameMode_ReplayTheater))
        return;

    if (!g_interfaces.player1.IsCharDataNullPtr() && !g_interfaces.player2.IsCharDataNullPtr())
    {
        player1.updateCharData(g_interfaces.player1);
        player2.updateCharData(g_interfaces.player2);

        if (hasWorldTimeMoved())
        {
            computeGaps(player1, playersInteraction.p1Gap, playersInteraction.p1GapDisplay);
            computeGaps(player2, playersInteraction.p2Gap, playersInteraction.p2GapDisplay);
            getFrameAdvantage(player1, player2);

            player1.updatePreviousState();
            player2.updatePreviousState();
        }
    }
}