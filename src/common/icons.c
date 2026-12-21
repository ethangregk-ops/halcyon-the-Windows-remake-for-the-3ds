/* Halcyon icon set - original 16x16 pixel art */
#include "ui.h"
/* desktop set, in the style of 90s desktops (original drawings) */
const char *const icon_system[] = {
"................","..kkkkkkkkkkkk..","..khhhhhhhhhhsk.","..khkkkkkkkkhsk.","..khkttttttkhsk.",
"..khktwwtttkhsk.","..khktwttttkhsk.","..khkttttttkhsk.","..khkkkkkkkkhsk.","..khhhhhhhhhhsk.",
"...kssssssssk...",".kkkkkkkkkkkkkk.",".khhhhhhhhhhhhsk",".khhhhhhhhgghhsk",".ksssssssssssssk",
"..kkkkkkkkkkkkk."};
const char *const icon_files[] = {
"................","................","..kkkkk.........",".kyywyyk........",".kywyyyykkkkkkk.",
".kwyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",
".kyyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",".kuuuuuuuuuuuuuk",".kkkkkkkkkkkkkkk",
"................"};
const char *const icon_folder[] = {
"................","................","..kkkkk.........",".kyywyyk........",".kywyyyykkkkkkk.",
".kwyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",
".kyyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",".kyyyyyyyyyyyyuk",".kuuuuuuuuuuuuuk",".kkkkkkkkkkkkkkk",
"................"};
const char *const icon_notes[] = {
"................","..k.k.k.k.k.k...",".kekekekekekek..",".kwwwwwwwwwwwk..",".kwbbbbbbbbbwk..",
".kwwwwwwwwwwwk..",".kwbbbbbbbbbwk..",".kwwwwwwwwwwwk..",".kwbbbbbbwwwwk..",".kwwwwwwwwwwwkk.",
".kwbbbbbbbbwk.ok",".kwwwwwwwwwk.oyk",".kwbbbbbbwwkoyk.",".kwwwwwwwwwknk..",".kkkkkkkkkkkk...",
"................"};
const char *const icon_music[] = {
"................","......kkkkkkkk..","......kbbbbbbk..","......kkkkkkkk..","......k......k..",
"......k......k..","......k......k..","......k......k..","......k......k..","....kkk....kkk..",
"...kbbbk..kbbbk.","...kbbbk..kbbbk.","....kkk....kkk..","................","................",
"................"};
const char *const icon_cards[] = {
"................","..kkkkkkkk......","..kwwwwwwk......","..kwrrwwwkkkkkk.","..kwrwwwwkwwwwk.",
"..kwwwrwwkwkkwk.","..kwwrrrwkwkkwk.","..kwwwrwwkkkkkk.","..kwwwwwwkwwwwk.","..kwwwwrwkwkkwk.",
"..kwwwrrwkwkkwk.","..kkkkkkkkwwwwk.","........kwwwwwk.","........kkkkkkk.","................",
"................"};
const char *const icon_pinball[] = {
"................","...kkkkkkkkkk...","..kbbbbbbbbbbk..","..kbrrbbbbrrbk..","..kbrrbbbbrrbk..",
"..kbbbbbbbbbbk..","..kbbbbrrbbbbk..","..kbbbbrrbbbbk..","..kbbbbbbbbbbk..","..kbbbbwwbbbbk..",
"..kbbbbwwbbbbk..","..kbwwbbbbwwbk..","..kbbwwbbwwbbk..","..kbbbbbbbbbbk..","...kkkkkkkkkk...",
"................"};
const char *const icon_recorder[] = {
"................","......kkkk......",".....keeeek.....",".....kesesk.....",".....keeeek.....",
".....kesesk.....",".....keeeek.....",".....kesesk.....",".....keeeek.....","...k..kkkk..k...",
"...k........k...","....kk....kk....","......kkkk......","........k.......","......kkkkk.....",
"................"};
const char *const icon_calendar[] = {
"................",".kkkkkkkkkkkkkk.",".krrrrrrrrrrrrk.",".krrwrrrrrrwrrk.",".kkkkkkkkkkkkkk.",
".kwwwwwwwwwwwwk.",".kwkkwkkwkkwkkk.",".kwwwwwwwwwwwwk.",".kwkkwkkwrrwkkk.",".kwwwwwwwrrwwwk.",
".kwkkwkkwkkwkkk.",".kwwwwwwwwwwwwk.",".kwkkwkkwkkwwwk.",".kwwwwwwwwwwwwk.",".kkkkkkkkkkkkkk.",
"................"};
const char *const icon_inbox[] = {
"................","................","....kkkkkkkk....","....kwwwwwwk....","....kwkwwkwk....",
"....kwwkkwwk....","....kwwwwwwk....",".kkkkkkkkkkkkkk.",".kbbbbbbbbbbbbk.",".kbwwwwwwwwwwbk.",
".kbwwwwwwwwwwbk.",".kbbbbbbbbbbbbk.",".kvvvvvvvvvvvvk.","..kkkkkkkkkkkk..","................",
"................"};
const char *const icon_recycle[] = {
"................","................","..kkkkkkkkkkkk..",".kwwwwwwwwwwwwsk",".kssssssssssssk.",
"..kesesesesesk..","..ksesesesesek..","..kesesesesesk..","..ksesesesesek..","...kesesesesk...",
"...ksesesesek...","...kesesesesk...","...ksesesesek...","....kesesesk....","....ksesesek....",
"....kkkkkkkk...."};
const char *const icon_recycle_full[] = {
"....kkk..kk.....","..kwwwwkkwwwk...","..kkkkkkkkkkkk..",".kwwwwwwwwwwwwsk",".kssssssssssssk.",
"..kewwwwewwwwk..","..kwewwwwewwwk..","..kwwewwwwewwk..","..ksesesesesek..","...kesesesesk...",
"...ksesesesek...","...kesesesesk...","...ksesesesek...","....kesesesk....","....ksesesek....",
"....kkkkkkkk...."};
const char *const icon_network[] = {
"................",".kkkkk....kkkkk.",".kttwk....kttwk.",".ktttk....ktttk.",".kkkkk....kkkkk.",
"..kkk......kkk..","...k........k...","...kkkkkkkkkk...",".......k........",".....kkkkk......",
".....kttwk......",".....ktttk......",".....kkkkk......","......kkk.......","....khhhhhk.....",
"................"};
const char *const icon_reader[] = {
"................",".kkkkkkkkkk.....",".kwwwwwwwwkk....",".kwsssssswkwk...",".kwwwwwwwwkkkk..",
".kwssssssswwwk..",".kwwwwwwwwwwwk..",".kwsssssssssswk.",".kwwwwwwwwwwwk..",".kwsssssssssswk.",
".kwwwwwwwwwwwk..",".kwssssssswwwk..",".kwwwwwwwwwwwk..",".kkkkkkkkkkkkk..","................","................"};
const char *const icon_abacus[] = {
"................","..nnnnnnnnnnnn..","..n..........n..","..nerrereeeren..","..nkkkkkkkkkkn..",
"..nebbebbbeebn..","..nkkkkkkkkkkn..","..negeggegeggn..","..nkkkkkkkkkkn..","..neyyyeyeyeyn..",
"..nkkkkkkkkkkn..","..neooeoeooeon..","..n..........n..","..nnnnnnnnnnnn..","................","................"};
const char *const icon_sketch[] = {
"................","...........kk...","..........kyyk..",".........kyyk...","........kyyk....",
".......kyyk.....","......kyyk......",".....knnk.......","....kssk........","...kkk..........",
"................",".rrr..bbb..ggg..","rrrrr.bbbb.gggg.",".rrr..bbb..ggg..","................","................"};
const char *const icon_sweeper[] = {
"................","................","......k.........","......k.........","..k.kkkkk.k.....",
"...kkkkkkk......","..kkwwkkkkk.....","..kkwwkkkkk.....","kkkkkkkkkkkkk...","..kkkkkkkkk.....",
"..kkkkkkkkk.....","...kkkkkkk......","..k.kkkkk.k.....","......k.........","......k.........","................"};
const char *const icon_clock[] = {
"................",".....kkkkkk.....","...kkwwwwwwkk...","..kwwwwkwwwwwk..",".kwwwwwkwwwwwwk.",
".kwwwwwkwwwwwwk.","kwwwwwwkwwwwwwwk","kwwwwwwkkkkkwwwk","kwwwwwwwwwwwwwwk","kwwwwwwwwwwwwwwk",
".kwwwwwwwwwwwwk.",".kwwwwwwwwwwwwk.","..kwwwwwwwwwwk..","...kkwwwwwwkk...",".....kkkkkk.....","................"};
const char *const icon_sun[] = {
"................","................",".......o........","...o...o...o....","....o.....o.....",
"......yyy.......",".....yyyyy......","oo..yyyyyyy..oo.","....yyyyyyy.....","bbbbbbbbbbbbbbb.",
"................","..bbbbbbbbbbb...","................","....bbbbbbb.....","................","................"};
const char *const icon_power[] = {
"................","................","......rr........","...r..rr..r.....","..rr..rr..rr....",
".rr...rr...rr...",".rr...rr...rr...",".rr.........rr..",".rr.........rr..",".rr.........rr..",
"..rr.......rr...","...rrr...rrr....","....rrrrrrr.....","................","................","................"};
const char *const icon_doc[] = {
"................","..kkkkkkkk......","..kwwwwwwkk.....","..kwssssswkk....","..kwwwwwwkkkk...",
"..kwssssswwwk...","..kwwwwwwwwwk...","..kwsssssssswk..","..kwwwwwwwwwk...","..kwsssssssswk..",
"..kwwwwwwwwwk...","..kwwwwwwwwwk...","..kkkkkkkkkkk...","................","................","................"};
const char *const icon_pictures[] = {
"................","kkkkkkkkkkkkkkkk","kwwwwwwwwwwwwwwk","kwccccccccccccwk","kwccccccccyyccwk","kwcccccccyyyycwk",
"kwccccccccyyccwk","kwccccgcccccccwk","kwcccgggccccccwk","kwccgggggcccgcwk","kwcgggggggcgggwk","kwgggggggggggggk",
"kwgggggggggggggk","kwwwwwwwwwwwwwwk","kkkkkkkkkkkkkkkk","................"};
const char *const icon_web[] = {
"................",".....bbbbbb.....","...bbcbbbbcbb...","..bcccbbbbcccb..",".bccgggbbcccccb.",
".bcgggggbccbccb.","bccgggggbbcbbccb","bccggggbbbbbbccb","bcccgggbbbggbccb","bccccggbbgggbbcb",
".bccccgbbggbbcb.",".bcccccbbbbbccb.","..bcccccbbbccb..","...bbcccbbcbb...",".....bbbbbb.....","................"};
/* Video: a film frame with a play triangle */
const char *const icon_video[] = {
"................","kkkkkkkkkkkkkkkk","kwkwkwkwkwkwkwkk","kkkkkkkkkkkkkkkk","kbbbbbbbbbbbbbbk","kbbbbwbbbbbbbbbk",
"kbbbbwwbbbbbbbbk","kbbbbwwwbbbbbbbk","kbbbbwwwwbbbbbbk","kbbbbwwwbbbbbbbk","kbbbbwwbbbbbbbbk","kbbbbwbbbbbbbbbk",
"kkkkkkkkkkkkkkkk","kwkwkwkwkwkwkwkk","kkkkkkkkkkkkkkkk","................"};
