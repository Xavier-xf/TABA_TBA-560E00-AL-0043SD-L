#ifndef UI_DIGIT_OUTLINES_H
#define UI_DIGIT_OUTLINES_H

/* U+0030..0039 from Noto Sans CJK SC Regular 2.004 (SIL OFL 1.1).
 * FreeType unhinted outlines: x / advance and (y - yMin) / (yMax - yMin),
 * both scaled to 1024. Tags: 1 = on curve, 2 = cubic control point.
 * Digit 1 has no base serif.
 * Normalising ink height keeps the flat and round digits on the same rows.
 */
enum { DIGIT_MAX_POINTS = 50 };

typedef struct {
    short x, y;
    char tag;
} digit_point;

typedef struct {
    short count;
    short ends[3];
    const digit_point *points;
} digit_outline;

static const digit_outline digit_outlines[10] = {
    {2, {11, 23}, (const digit_point[]){ /* 0 */
        {513,0,1}, {769,0,2}, {934,170,2}, {934,515,1}, {934,858,2}, {769,1024,2},
        {513,1024,1}, {255,1024,2}, {92,858,2}, {92,515,1}, {92,170,2}, {255,0,2},
        {513,100,1}, {360,100,2}, {255,225,2}, {255,515,1}, {255,804,2}, {360,927,2},
        {513,927,1}, {666,927,2}, {771,804,2}, {771,515,1}, {771,225,2}, {666,100,2},
    }},
    {1, {8}, (const digit_point[]){ /* 1 */
        {465,0,1}, {633,0,1}, {633,1024,1}, {504,1024,1}, {430,992,2}, {343,968,2},
        {223,951,1}, {223,870,1}, {465,870,1},
    }},
    {1, {25}, (const digit_point[]){ /* 2 */
        {81,0,1}, {932,0,1}, {932,108,1}, {557,108,1}, {489,108,2}, {406,103,2},
        {336,99,1}, {653,323,2}, {867,527,2}, {867,729,1}, {867,907,2}, {714,1024,2},
        {472,1024,1}, {301,1024,2}, {183,966,2}, {74,877,1}, {172,806,1}, {247,873,2},
        {341,922,2}, {452,922,1}, {620,922,2}, {701,839,2}, {701,723,1}, {701,550,2},
        {506,350,2}, {81,74,1},
    }},
    {1, {39}, (const digit_point[]){ /* 3 */
        {485,0,1}, {727,0,2}, {921,105,2}, {921,282,1}, {921,418,2}, {793,505,2},
        {635,533,1}, {635,540,1}, {779,576,2}, {875,657,2}, {875,777,1}, {875,934,2},
        {708,1024,2}, {480,1024,1}, {325,1024,2}, {205,974,2}, {103,907,1}, {194,828,1},
        {271,885,2}, {365,924,2}, {474,924,1}, {616,924,2}, {703,862,2}, {703,768,1},
        {703,661,2}, {609,579,2}, {328,579,1}, {328,484,1}, {642,484,2}, {749,406,2},
        {749,286,1}, {749,173,2}, {637,103,2}, {474,103,1}, {321,103,2}, {220,157,2},
        {140,216,1}, {54,136,1}, {142,65,2}, {275,0,2},
    }},
    {2, {10, 20}, (const digit_point[]){ /* 4 */
        {627,0,1}, {786,0,1}, {786,282,1}, {967,282,1}, {967,384,1}, {786,384,1},
        {786,1024,1}, {600,1024,1}, {37,366,1}, {37,282,1}, {627,282,1}, {627,384,1},
        {212,384,1}, {520,733,1}, {559,784,2}, {596,835,2}, {629,884,1}, {637,884,1},
        {633,833,2}, {627,749,2}, {627,698,1},
    }},
    {1, {30}, (const digit_point[]){ /* 5 */
        {483,0,1}, {710,0,2}, {926,125,2}, {926,345,1}, {926,567,2}, {742,666,2},
        {518,666,1}, {437,666,2}, {376,651,2}, {316,626,1}, {351,917,1}, {860,917,1},
        {860,1024,1}, {203,1024,1}, {159,555,1}, {249,512,1}, {327,550,2}, {384,571,2},
        {474,571,1}, {644,571,2}, {755,486,2}, {755,342,1}, {755,195,2}, {627,104,2},
        {467,104,1}, {310,104,2}, {210,158,2}, {135,216,1}, {50,133,1}, {142,66,2},
        {271,0,2},
    }},
    {2, {24, 36}, (const digit_point[]){ /* 6 */
        {555,0,1}, {766,0,2}, {945,130,2}, {945,321,1}, {945,529,2}, {797,631,2},
        {568,631,1}, {463,631,2}, {345,587,2}, {262,513,1}, {269,819,2}, {423,923,2},
        {611,923,1}, {692,923,2}, {773,893,2}, {825,847,1}, {921,923,1}, {845,982,2},
        {744,1024,2}, {603,1024,1}, {341,1024,2}, {103,877,2}, {103,490,1}, {103,163,2},
        {297,0,2}, {266,414,1}, {354,506,2}, {458,540,2}, {541,540,1}, {705,540,2},
        {784,455,2}, {784,321,1}, {784,186,2}, {685,97,2}, {555,97,1}, {386,97,2},
        {284,209,2},
    }},
    {1, {10}, (const digit_point[]){ /* 7 */
        {365,0,1}, {541,0,1}, {563,401,2}, {620,640,2}, {937,947,1}, {937,1024,1},
        {90,1024,1}, {90,915,1}, {747,915,1}, {482,636,2}, {389,388,2},
    }},
    {3, {25, 37, 49}, (const digit_point[]){ /* 8 */
        {517,0,1}, {769,0,2}, {939,112,2}, {939,256,1}, {939,392,2}, {830,467,2},
        {712,517,1}, {712,523,1}, {792,569,2}, {891,659,2}, {891,763,1}, {891,916,2},
        {751,1024,2}, {520,1024,1}, {310,1024,2}, {149,923,2}, {149,772,1}, {149,668,2},
        {234,594,2}, {332,544,1}, {332,538,1}, {208,490,2}, {85,396,2}, {85,264,1},
        {85,111,2}, {266,0,2}, {609,556,1}, {448,602,2}, {303,655,2}, {303,772,1},
        {303,868,2}, {393,932,2}, {518,932,1}, {662,932,2}, {747,855,2}, {747,756,1},
        {747,683,2}, {699,615,2}, {518,92,1}, {356,92,2}, {234,169,2}, {234,275,1},
        {234,369,2}, {312,448,2}, {421,499,1}, {613,442,2}, {779,394,2}, {779,260,1},
        {779,161,2}, {675,92,2},
    }},
    {2, {24, 36}, (const digit_point[]){ /* 9 */
        {434,0,1}, {686,0,2}, {924,154,2}, {924,554,1}, {924,869,2}, {729,1024,2},
        {469,1024,1}, {258,1024,2}, {81,896,2}, {81,703,1}, {81,499,2}, {229,393,2},
        {454,393,1}, {566,393,2}, {683,440,2}, {766,513,1}, {753,206,2}, {601,103,2},
        {428,103,1}, {339,103,2}, {258,131,2}, {199,178,1}, {107,101,1}, {183,43,2},
        {286,0,2}, {764,617,1}, {673,522,2}, {572,484,2}, {482,484,1}, {321,484,2},
        {240,571,2}, {240,703,1}, {240,839,2}, {339,928,2}, {470,928,1}, {642,928,2},
        {745,820,2},
    }},
};

/* Retain the font notice in the shipped application as well as this header. */
static const char digit_font_license[] __attribute__((used)) =
    "UI digit outlines derived from Noto Sans CJK SC Regular 2.004\n"
    "Copyright 2014-2021 Adobe (http://www.adobe.com/).\n"
    "Copyright 2010-2012 Google Corporation.\n"
    "\n"
    "-----------------------------------------------------------\n"
    "SIL OPEN FONT LICENSE Version 1.1 - 26 February 2007\n"
    "-----------------------------------------------------------\n"
    "\n"
    "PREAMBLE\n"
    "\n"
    "The goals of the Open Font License (OFL) are to stimulate worldwide\n"
    "development of collaborative font projects, to support the font\n"
    "creation efforts of academic and linguistic communities, and to provide\n"
    "a free and open framework in which fonts may be shared and improved in\n"
    "partnership with others.\n"
    "\n"
    "The OFL allows the licensed fonts to be used, studied, modified and\n"
    "redistributed freely as long as they are not sold by themselves. The\n"
    "fonts, including any derivative works, can be bundled, embedded,\n"
    "redistributed and/or sold with any software provided that any reserved\n"
    "names are not used by derivative works. The fonts and derivatives,\n"
    "however, cannot be released under any other type of license. The\n"
    "requirement for fonts to remain under this license does not apply to\n"
    "any document created using the fonts or their derivatives.\n"
    "\n"
    "DEFINITIONS\n"
    "\n"
    "\"Font Software\" refers to the set of files released by the Copyright\n"
    "Holder(s) under this license and clearly marked as such. This may\n"
    "include source files, build scripts and documentation.\n"
    "\n"
    "\"Reserved Font Name\" refers to any names specified as such after the\n"
    "copyright statement(s).\n"
    "\n"
    "\"Original Version\" refers to the collection of Font Software components\n"
    "as distributed by the Copyright Holder(s).\n"
    "\n"
    "\"Modified Version\" refers to any derivative made by adding to,\n"
    "deleting, or substituting -- in part or in whole -- any of the\n"
    "components of the Original Version, by changing formats or by porting\n"
    "the Font Software to a new environment.\n"
    "\n"
    "\"Author\" refers to any designer, engineer, programmer, technical writer\n"
    "or other person who contributed to the Font Software.\n"
    "\n"
    "PERMISSION & CONDITIONS\n"
    "\n"
    "Permission is hereby granted, free of charge, to any person obtaining a\n"
    "copy of the Font Software, to use, study, copy, merge, embed, modify,\n"
    "redistribute, and sell modified and unmodified copies of the Font\n"
    "Software, subject to the following conditions:\n"
    "\n"
    "1) Neither the Font Software nor any of its individual components, in\n"
    "Original or Modified Versions, may be sold by itself.\n"
    "\n"
    "2) Original or Modified Versions of the Font Software may be bundled,\n"
    "redistributed and/or sold with any software, provided that each copy\n"
    "contains the above copyright notice and this license. These can be\n"
    "included either as stand-alone text files, human-readable headers or\n"
    "in the appropriate machine-readable metadata fields within text or\n"
    "binary files as long as those fields can be easily viewed by the user.\n"
    "\n"
    "3) No Modified Version of the Font Software may use the Reserved Font\n"
    "Name(s) unless explicit written permission is granted by the\n"
    "corresponding Copyright Holder. This restriction only applies to the\n"
    "primary font name as presented to the users.\n"
    "\n"
    "4) The name(s) of the Copyright Holder(s) or the Author(s) of the Font\n"
    "Software shall not be used to promote, endorse or advertise any\n"
    "Modified Version, except to acknowledge the contribution(s) of the\n"
    "Copyright Holder(s) and the Author(s) or with their explicit written\n"
    "permission.\n"
    "\n"
    "5) The Font Software, modified or unmodified, in part or in whole, must\n"
    "be distributed entirely under this license, and must not be distributed\n"
    "under any other license. The requirement for fonts to remain under this\n"
    "license does not apply to any document created using the Font Software.\n"
    "\n"
    "TERMINATION\n"
    "\n"
    "This license becomes null and void if any of the above conditions are\n"
    "not met.\n"
    "\n"
    "DISCLAIMER\n"
    "\n"
    "THE FONT SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND,\n"
    "EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO ANY WARRANTIES OF\n"
    "MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT\n"
    "OF COPYRIGHT, PATENT, TRADEMARK, OR OTHER RIGHT. IN NO EVENT SHALL THE\n"
    "COPYRIGHT HOLDER BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,\n"
    "INCLUDING ANY GENERAL, SPECIAL, INDIRECT, INCIDENTAL, OR CONSEQUENTIAL\n"
    "DAMAGES, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING\n"
    "FROM, OUT OF THE USE OR INABILITY TO USE THE FONT SOFTWARE OR FROM\n"
    "OTHER DEALINGS IN THE FONT SOFTWARE.\n";

#endif
