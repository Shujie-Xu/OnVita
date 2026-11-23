/* -*- C++ -*-
 * 
 *  onscripter_main.cpp -- main function of ONScripter
 *
 *  Copyright (c) 2001-2018 Ogapee. All rights reserved.
 *            (C) 2014-2019 jh10001 <jh10001@live.cn>
 *            (C) 2019-2019 wetor(����W���) <maho.wang>
 *            (c) 2022-2022 Yurisizuku 
 *  ogapee@aqua.dti2.ne.jp
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include "ONScripter.h"
#include "Utils.h"
#include "Perf.h"
#include "gbk2utf16.h"
#include "sjis2utf16.h"
#include "version.h"
#if defined(PSV)
#include "Launcher.h"
#endif

ONScripter ons;
Coding2UTF16 *coding2utf16 = NULL;

void optionHelp()
{
    printf( "Usage: onscripter [option ...]\n" );
    printf( "      --cdaudio\t\tuse CD audio if available\n");
    printf( "      --cdnumber no\tchoose the CD-ROM drive number\n");
    printf( "  -f, --font file\tset a TTF font file\n");
    printf( "      --registry file\tset a registry file\n");
    printf( "      --dll file\tset a dll file\n");
    printf( "  -r, --root path\tset the root path to the archives\n");
    printf( "      --fullscreen\tstart in fullscreen mode\n");
    printf( "      --window\t\tstart in windowed mode\n");
    printf( "      --no-glow\t\tleave the bars around the picture black\n");
    printf( "      --force-button-shortcut\tignore useescspc and getenter command\n");
    printf( "      --enable-wheeldown-advance\tadvance the text on mouse wheel down\n");
    printf( "      --disable-rescale\tdo not rescale the images in the archives\n");
    printf( "      --render-font-outline\trender the outline of a text instead of casting a shadow\n");
    printf( "      --edit\t\tenable online modification of the volume and variables when 'z' is pressed\n");
    printf( "      --key-exe file\tset a file (*.EXE) that includes a key table\n");
    printf( "      --enc:sjis\tuse sjis coding script\n");
    printf( "      --debug:1\t\tprint debug info\n");
    printf( "      --fontcache\tcache default font\n");
    printf( "      --no-vsync\tpresent frames without waiting for vertical sync\n");
#if defined(PSV)
    printf( "      --touch mode\tuse the touch panels: off, front (default) or both\n");
    printf( "      --confirm button\tadvance the text with circle (default) or cross\n");
#endif
    printf( "      --perf\t\ttime the engine stages and write perf.txt to the save directory on exit\n");
    printf( "  -h, --help\t\tshow this help and exit\n");
    printf( "  -v, --version\t\tshow the version information and exit\n");
    exit(0);
}

void optionVersion()
{
    printf("Written by Ogapee <ogapee@aqua.dti2.ne.jp>\n\n");
    printf("Copyright (c) 2001-2018 Ogapee.\n\
                              (C) 2014-2018 jh10001<jh10001@live.cn>\n");
    printf("This is free software; see the source for copying conditions.\n");
    exit(0);
}

void parseOption(int argc, char *argv[]) {
    while (argc > 0) 
    {
        if ( argv[0][0] == '-' )
        {
            if ( !strcmp( argv[0]+1, "h" ) || !strcmp( argv[0]+1, "-help" ) ){
                optionHelp();
            }
            else if ( !strcmp( argv[0]+1, "v" ) || !strcmp( argv[0]+1, "-version" ) ){
                optionVersion();
            }
            else if ( !strcmp( argv[0]+1, "-cdaudio" ) ){
                ons.enableCDAudio();
            }
            else if ( !strcmp( argv[0]+1, "-cdnumber" ) ){
                argc--;
                argv++;
                ons.setCDNumber(atoi(argv[0]));
            }
            else if ( !strcmp( argv[0]+1, "f" ) || !strcmp( argv[0]+1, "-font" ) ){
                argc--;
                argv++;
                ons.setFontFile(argv[0]);
            }
            else if ( !strcmp( argv[0]+1, "-registry" ) ){
                argc--;
                argv++;
                ons.setRegistryFile(argv[0]);
            }
            else if ( !strcmp( argv[0]+1, "-dll" ) ){
                argc--;
                argv++;
                ons.setDLLFile(argv[0]);
            }
            else if ( !strcmp( argv[0]+1, "r" ) || !strcmp( argv[0]+1, "-root" ) ){
                argc--;
                argv++;
                ons.setArchivePath(argv[0]);
            }
            else if ( !strcmp( argv[0]+1, "-fullscreen" ) ){
                ons.setFullscreenMode();
            }
            else if ( !strcmp( argv[0]+1, "-window" ) ){
                ons.setWindowMode();
            }
            else if ( !strcmp( argv[0]+1, "-no-glow" ) ){
                ons.disableGlow();
            }
            else if ( !strcmp( argv[0]+1, "-force-button-shortcut" ) ){
                ons.enableButtonShortCut();
            }
            else if ( !strcmp( argv[0]+1, "-enable-wheeldown-advance" ) ){
                ons.enableWheelDownAdvance();
            }
            else if ( !strcmp( argv[0]+1, "-disable-rescale" ) ){
                ons.disableRescale();
            }
            else if ( !strcmp( argv[0]+1, "-render-font-outline" ) ){
                ons.renderFontOutline();
            }
            else if ( !strcmp( argv[0]+1, "-edit" ) ){
                ons.enableEdit();
            }
            else if ( !strcmp( argv[0]+1, "-key-exe" ) ){
                argc--;
                argv++;
                ons.setKeyEXE(argv[0]);
            }
            else if (!strcmp(argv[0]+1, "-enc:sjis")){
                if (coding2utf16 == NULL) coding2utf16 = new SJIS2UTF16();
            }
            else if (!strcmp(argv[0]+1, "-debug:1")){
                ons.setDebugLevel(1);
            }
            else if (!strcmp(argv[0]+1, "-fontcache")){
                ons.setFontCache();
            }
			else if (!strcmp(argv[0]+1, "-no-vsync")){
			    ons.setVsyncOff();
			}
            else if (!strcmp(argv[0]+1, "-perf")){
                perf::enabled = true;
            }
#if defined(PSV)
            else if ( !strcmp(argv[0]+1, "-compatible") ){
                ons.setCompatibilityMode();
            }
            else if ( !strcmp(argv[0] + 1, "-save-dir") ){
                argc--;
                argv++;
                ons.setSaveDir(argv[0]);
            }
            else if ( !strcmp(argv[0]+1, "-touch") ){
                argc--;
                argv++;
                ons.setTouchMode(argv[0]);
            }
            else if ( !strcmp(argv[0]+1, "-confirm") ){
                argc--;
                argv++;
                ons.setConfirmButton(argv[0]);
            }
#endif
            else{
                utils::printInfo(" unknown option %s\n", argv[0]);
            }
        }
        else{
            optionHelp();
        }
        argc--;
        argv++;
    }
}

extern "C"
{
    int ons_main(int argc, char *argv[])
    {
        utils::printInfo("OnVita %s (ONScripter-Jh %s, %s, %d.%02d)\n",
            ONVITA_VERSION, ONS_JH_VERSION, ONS_VERSION, NSC_VERSION / 100, NSC_VERSION % 100);
        for(int i=0; i<argc; i++)
		{
			SDL_Log("## ons_main argv[%d] %s\n", i, argv[i]);
		}
    #if defined(PSV)
        // Applications start below the maximum clocks; run CPU and GPU at full speed.
        scePowerSetArmClockFrequency(444);
        scePowerSetBusClockFrequency(222);
        scePowerSetGpuClockFrequency(222);
        scePowerSetGpuXbarClockFrequency(166);
        ons.setCompatibilityMode();
        ons.disableRescale();
        ons.enableButtonShortCut();
        // Glyphs are then read from memory instead of the memory card.
        ons.setFontCache();
    #endif

        // ----------------------------------------
        // Parse options
        argv++;
        parseOption(argc - 1, argv);
        const char *argfilename = "ons_args";
        FILE *fp = NULL;
        if (ons.getArchivePath()) {
            size_t len = strlen(ons.getArchivePath()) + strlen(argfilename) + 1;
            char *full_path = new char[len];
            sprintf(full_path, "%s%s", ons.getArchivePath(), argfilename);
            fp = fopen(full_path, "r");
            delete[] full_path;
        }
        else fp = fopen(argfilename, "r");
        if (fp) {
            char **args = new char*[16];
            int argn = 0;
            args[argn] = new char[64];
            while (argn < 16 && (fscanf(fp, "%63s", args[argn]) > 0)) {
                ++argn;
                if (argn < 16) args[argn] = new char[64];
            }
            fclose(fp);
            parseOption(argn, args);
            for (int i = 0; i < argn; ++i) delete[] args[i];
            delete[] args;
        }

        if (coding2utf16 == NULL) coding2utf16 = new GBK2UTF16();

        // ----------------------------------------
        // Run ONScripter
        if (ons.openScript()) exit(-1);
        if (ons.init()) exit(-1);
        SDL_Log("## after ons.init()");
        ons.executeLabel();
        exit(0);
    }
}

int main(int argc, char *argv[])
{
#if defined(PSV)
    // Started from the LiveArea: let the user pick a game, then restart with it.
    if (argc <= 1){
        std::vector<std::string> args = runLauncher({"ux0:OnVita", "uma0:OnVita", "imc0:OnVita", "ur0:OnVita", "ux0:onsemu", "uma0:onsemu", "imc0:onsemu", "ur0:onsemu"});
        if (args.empty()) return 0;
        std::vector<char*> exec_args;
        for (std::string &arg : args) exec_args.push_back(&arg[0]);
        exec_args.push_back(NULL);
        bool kirikiri = args[0] == KIRIKIRI_ARG;
        int ret = kirikiri ? sceAppMgrLoadExec("app0:krkr.bin", exec_args.data() + 1, NULL)
                           : sceAppMgrLoadExec("app0:eboot.bin", exec_args.data(), NULL);
        utils::printError("can't restart with %s: 0x%08x\n", args[1].c_str(), ret);
        return 1;
    }
#endif
    return ons_main(argc, argv);
}