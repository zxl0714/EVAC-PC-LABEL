extern "C"
#ifdef _WIN32
__declspec(dllimport)
#endif
int EvacDaioujouMain(int argc,char** argv);

int main(int argc,char** argv) {
    return EvacDaioujouMain(argc,argv);
}
