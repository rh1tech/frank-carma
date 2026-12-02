/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The network layer (dethrace's pc-all/allnet.c, BSD sockets) for a board
 * without one: PDNetInitialise fails, so the game offers no network play.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dr_types.h"
#include "pd/net.h"

void ClearupPDNetworkStuff(void) {
}

void MATTMessageCheck(char* pFunction_name, tNet_message* pMessage, int pAlleged_size) {
}

int GetMessageTypeFromMessage(char* pMessage_str) {
    return -1;
}

void MakeMessageToSend(int pMessage_type) {
}

int ReceiveHostResponses(void) {
    return 0;
}

int BroadcastMessage(void) {
    return 0;
}

int PDNetInitialise(void) {
    return 1; /* no network */
}

int PDNetShutdown(void) {
    return 0;
}

void PDNetStartProducingJoinList(void) {
}

void PDNetEndJoinList(void) {
}

int PDNetGetNextJoinGame(tNet_game_details* pGame, int pIndex) {
    return 0;
}

void PDNetDisposeGameDetails(tNet_game_details* pDetails) {
}

int PDNetHostGame(tNet_game_details* pDetails, char* pHost_name, void** pHost_address) {
    return 0;
}

int PDNetJoinGame(tNet_game_details* pDetails, char* pPlayer_name) {
    return 0;
}

void PDNetLeaveGame(tNet_game_details* pDetails) {
}

void PDNetHostFinishGame(tNet_game_details* pDetails) {
}

tU32 PDNetExtractGameID(tNet_game_details* pDetails) {
    return 0;
}

tPlayer_ID PDNetExtractPlayerID(tNet_game_details* pDetails) {
    return 0;
}

void PDNetObtainSystemUserName(char* pName, int pMax_length) {
    strncpy(pName, "FRANK", (size_t)pMax_length - 1);
    pName[pMax_length - 1] = 0;
}

int PDNetSendMessageToPlayer(tNet_game_details* pDetails, tNet_message* pMessage, tPlayer_ID pPlayer) {
    return 0;
}

int PDNetSendMessageToAllPlayers(tNet_game_details* pDetails, tNet_message* pMessage) {
    return 0;
}

tNet_message* PDNetGetNextMessage(tNet_game_details* pDetails, void** pSender_address) {
    return NULL;
}

tNet_message* PDNetAllocateMessage(tU32 pSize, tS32 pSize_decider) {
    return NULL;
}

void PDNetDisposeMessage(tNet_game_details* pDetails, tNet_message* pMessage) {
}

void PDNetSetPlayerSystemInfo(tNet_game_player_info* pPlayer, void* pSender_address) {
}

void PDNetDisposePlayer(tNet_game_player_info* pPlayer) {
}

int PDNetSendMessageToAddress(tNet_game_details* pDetails, tNet_message* pMessage, void* pAddress) {
    return 0;
}

int PDNetInitClient(tNet_game_details* pDetails) {
    return 1;
}

int PDNetGetHeaderSize(void) {
    return 0;
}
