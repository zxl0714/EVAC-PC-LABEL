#include "common/catalogue.h"
#include "backends/ps4/startup_load.h"
#include "common/ini.h"
#include "common/paths.h"
#include "common/ps4_program.h"
#include "backends/ps4/content/sfo.h"
#include "common/daioujou_music.h"
#include "common/verification_cache.h"
#include "launcher/arrange_status.h"
#include "common/settings.h"
#include "third_party/rexglue/include/rex/system/save_read_delay.h"
#include "third_party/rexglue/include/rex/input/intro_pacing.h"
#include "games/sdoj/performance/boot_read.h"
#include "games/sdoj/performance/replay_wake.h"
#include "common/window_geometry.h"
#include "common/config_update.h"
#include "launcher/window_size.h"
#include "launcher/strings.h"
#include "launcher/nickname.h"
#include "launcher/data_state.h"
#include "launcher/preferences.h"
#include "launcher/native_provider.h"
#include "launcher/inspection_queue.h"
#include "launcher/sdoj_project.h"
#include <Windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <chrono>
#include <thread>

using namespace cave;
namespace {
int checks = 0;
void Require(bool okay, const char* message) {
  ++checks;
  if (!okay) throw std::runtime_error(message);
}
template<class F> void Reject(F action, const char* message) {
  bool rejected = false;
  try { action(); } catch (const std::exception&) { rejected = true; }
  Require(rejected, message);
}
void NicknameChecks() {
  Require(NormalizeDisplayNickname("  Ｐｌａｙｅｒ　") == "Player","Nickname normalization drifted from community rules");
  Require(NormalizeDisplayNickname("\xff").empty(),"Malformed nickname accepted for preview");
  Require(LegacyDisplayNickname("Player") == "Player","Printable native name changed");
  Require(LegacyDisplayNickname("abcdefghijklmnop") == "abcdefghijklmno","Legacy byte limit changed");
  Require(LegacyDisplayNickname("友人") == "Player-797d0fd6","Native Unicode alias preview differs");
  Require(Ps4DisplayNickname("abcdefghijklmn小") == "abcdefghijklmn","PS4 split a UTF-8 codepoint");
  Require(Ps4DisplayNickname("abcdefghijklmnop") == "abcdefghijklmnop","PS4 exact-limit name shortened");
  const auto ini=Ini::Parse("");
  Require(launcher::NicknameIssues(ini,"Player").empty(),"Universal ASCII name warned");
  Require(launcher::NicknameIssues(ini,"Ｐｌａｙｅｒ").empty(),"NFKC-compatible fullwidth Latin falsely warned");
  const auto aliases=launcher::NicknameIssues(ini,"ルル");
  Require(aliases.size()==4,"Supported PS4 kana incorrectly warned / Xbox limitations missed");
  for(const auto& issue:aliases)Require(issue.alias && issue.missing==U"ル" && issue.native_name==LegacyDisplayNickname("ルル"),"Duplicate glyphs/alias mismatch");
  Require(std::any_of(aliases.begin(),aliases.end(),[](const auto& issue){return issue.game->id=="guwange";}),
          "Guwange native nickname alias warning missing");
  const auto symbols=launcher::NicknameIssues(ini,"A@A");
  Require(symbols.size()==6,"Missing PS4 ASCII glyph was not detected");
  Require(std::any_of(symbols.begin(),symbols.end(),[](const auto& issue){return issue.game->id=="garegga";}),
          "Accepted Garegga community title must participate in shared nickname warnings");
  for(const auto& issue:symbols)Require(!issue.alias && issue.missing==U"@","ASCII rule incorrectly applied to PS4 font");
  const auto astral=launcher::NicknameIssues(ini,"😀😀");
  for(const auto& issue:astral)Require(issue.game->integrated && issue.game->community_supported,"Unavailable title leaked into shared nickname warnings");
  Require(astral.size()==10,"Emoji missed in a title/font variant");
  for(const auto& issue:astral)Require(issue.missing==U"😀","Surrogate pair split or duplicate warning");
  const auto independent=Ini::Parse("[game.futari.community]\nnickname=Separate\n");
  const auto overridden=launcher::NicknameIssues(independent,"ルル");
  Require(overridden.size()==3 && std::none_of(overridden.begin(),overridden.end(),[](const auto& item){return item.game->id=="futari";}),"Independent game nickname warning leaked from shared form");
  Require(!launcher::HasNicknameGlyph("ketsui",U'路',"01.00") && launcher::HasNicknameGlyph("ketsui",U'路',"01.02"),"Ketsui base/update glyph differences ignored");
  Require(launcher::HasNicknameGlyph("feveron",U'魚') && !launcher::HasNicknameGlyph("feveron",U'黒') &&
          launcher::HasNicknameGlyph("esprade",U'黒'),"Feveron coverage must not inherit unavailable common glyphs");
  Require(launcher::HasNicknameGlyph("garegga",U'勲') && !launcher::HasNicknameGlyph("garegga",U'黒'),
          "Garegga nickname coverage must use its original font metadata");
  const auto feveron_missing=launcher::NicknameIssues(ini,"黒");
  Require(std::any_of(feveron_missing.begin(),feveron_missing.end(),[](const auto& issue){return issue.game->id=="feveron" && issue.missing==U"黒";}),
          "Feveron-specific missing glyph warning omitted");
  const auto long_name=launcher::NicknameIssues(ini,"abcdefghijklmnopq");
  Require(long_name.size()==10,"Native length loss not warned");
  for(const auto& issue:long_name)Require(issue.shortened && issue.missing.empty() && !issue.alias,"Length warning mislabeled as missing glyph");
  Require(launcher::NicknameCodepoints("Aル😀")==U"Aル😀","UTF-8 warning character decoding");
}
void Write(const fs::path& path, std::string_view bytes = "abc") {
  fs::create_directories(path.parent_path());
  std::ofstream file(path, std::ios::binary);
  file << bytes;
  if (!file) throw std::runtime_error("Test file write failed");
}
struct Fixture {
  fs::path temporary, root, data;
  Fixture() {
    auto base = fs::weakly_canonical(fs::temp_directory_path());
    std::array<unsigned char, 16> nonce{};
    if (BCryptGenRandom(nullptr, nonce.data(), ULONG(nonce.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
      throw std::runtime_error("Test nonce failed");
    std::string name = "cave-common-test-";
    for (auto n : nonce) name += std::to_string(n) + '-';
    temporary = base / name;
    if (!fs::create_directory(temporary)) throw std::runtime_error("Test directory collision");
    root = temporary / FromUtf8("合集 空格");
    data = temporary / FromUtf8("外部 游戏数据");
    fs::create_directories(root); fs::create_directories(data);
  }
  ~Fixture() {
    // Only remove the exact random directory created by this fixture.
    auto base = fs::weakly_canonical(fs::temp_directory_path());
    if (temporary.parent_path() == base && temporary.filename().native().starts_with(L"cave-common-test-")) {
      std::error_code error;
      fs::remove_all(temporary, error);
    }
  }
};
void NestedRootChecks(Fixture& fixture) {
  constexpr std::string_view hash="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
  for(const auto entry:{"default.xex","eboot.bin"}) {
    const auto source=fixture.temporary/FromUtf8(std::string("层级检查 ")+entry);
    const auto inner=source/FromUtf8("压缩包外层")/FromUtf8("实际游戏根目录");
    const std::array files{DataFile{entry,3,hash,true},DataFile{"res/asset.bin",3,hash,false}};
    Game game{"fixture","Fixture",entry==std::string_view("default.xex")?"xbox360":"ps4",
              "game-data/fixture","runtime/fake.exe",true,false,files,{}};
    Write(source/"README.txt","authored placement instructions");
    auto inspect=[&](const auto& data){return Inspect(game,fixture.root,data,CheckLevel::Full);};
    Require(inspect(source).state=="missing_data","placement-only directory is not an installed game");
    Write(inner/entry);Write(inner/"res/asset.bin");
    const auto nested=inspect(source);
    Require(nested.state=="nested_data" && nested.data_state==DataState::Nested &&
            nested.candidate_roots==std::vector<std::string>{Utf8(inner)} && nested.hashes_checked==0,
            "nested directory hint identifies a root but never claims data validation");
    Require(nested.data_dir==source && nested.reason.find(entry)!=std::string::npos &&
            nested.problems.front().find(Utf8(inner))!=std::string::npos,
            "nested hint retains original selection and names the actual directory");
    Require(inspect(inner).state=="ready","explicitly selected inner directory still undergoes complete validation");
    const auto alternative=source/FromUtf8("另一个候选");Write(alternative/entry);
    Require(inspect(source).candidate_roots.size()==2,"multiple candidates are reported, not chosen automatically");
    Write(source/entry,"xyz");
    Require(inspect(source).state=="unsupported_version" && inspect(source).candidate_roots.empty(),
            "a present but wrong root program cannot be hidden by a nested candidate");
    const auto too_deep=fixture.temporary/FromUtf8(std::string("更深 ")+entry);
    Write(too_deep/"a/b/c"/entry);
    Require(inspect(too_deep).state=="missing_data" && inspect(too_deep).candidate_roots.empty(),
            "hint search is restricted to two wrapper levels");
  }
}
void ArrangePlacementChecks(Fixture& fixture) {
  using namespace cave::daioujou;
  const auto data=fixture.temporary/FromUtf8("外部 大往生 数据");
  VerificationCache cache(fixture.root);
  const auto inspect=[&](CheckLevel level=CheckLevel::Quick){return InspectArrangeMusic(data,level,&cache);};
  Require(inspect().state==ArrangeState::Absent,"Absent optional music must be silent");
  Write(data/"x-arrange/README.txt","Optional music guide");
  Require(inspect().state==ArrangeState::Absent,"Placement guide must not enable music");
  const auto banks=ArrangeBanks();
  Write(data/"x-arrange"/banks[0].name,std::string(static_cast<size_t>(banks[0].bytes),'x'));
  const auto missing=inspect();
  Require(missing.state==ArrangeState::Missing && missing.file==banks[1].name,"Report the missing bank filename");
  for(const auto language:{launcher::Language::Chinese,launcher::Language::English,launcher::Language::Japanese})
    Require(launcher::ArrangeWarning(missing,language).find(FromUtf8(banks[1].name).native())!=std::wstring::npos,
            "Music warning needs a filename in every language");
  Write(data/"x-arrange"/banks[1].name,"wrong wave bank");
  const auto invalid=inspect();
  Require(invalid.state==ArrangeState::Invalid && invalid.file==banks[1].name,"Report a wrong bank without affecting base readiness");
  Require(cache.reads==0,"Quick library checks must not hash music banks");
  Require(inspect(CheckLevel::Full).state==ArrangeState::Invalid && cache.reads==1,"Full checks reject same-size invalid bank content");
  unsigned emitted{};
  Reject([&]{ReadArrangeWaves(data,[&](auto,auto){++emitted;},&cache);},"Invalid banks must never emit playable music");
  Require(emitted==0,"Invalid source emitted music");
  fs::remove(data/"x-arrange"/banks[0].name);fs::remove(data/"x-arrange"/banks[1].name);
  Write(fixture.root/"user-data/daioujou/x-arrange/ddo_arr_stg1.wav","old imported music");
  Require(inspect(CheckLevel::Full).state==ArrangeState::Absent,"Removing sources must disable music despite an old import");
  Require(launcher::ArrangeWarning(inspect(),launcher::Language::English).empty(),"Absent music should have no warning");
}
void DataVariantChecks(Fixture& fixture) {
  const auto source=fixture.temporary/"version-fixture";
  Write(source/"eboot.bin","abc");const auto base_hash=Sha256(source/"eboot.bin");
  Write(source/"eboot.bin","def");const auto update_hash=Sha256(source/"eboot.bin");
  const std::array base_files{DataFile{"eboot.bin",3,base_hash,true},DataFile{"core.prx",3,base_hash,true},DataFile{"asset.bin",3,base_hash,false}};
  const std::array update_files{DataFile{"eboot.bin",3,update_hash,true},DataFile{"core.prx",3,update_hash,true},DataFile{"asset.bin",3,base_hash,false},DataFile{"patch.bin",3,update_hash,false}};
  Write(source/"wrapper.bin","wrapped");const auto wrapper_hash=Sha256(source/"wrapper.bin");
  const std::array wrapped_files{DataFile{"eboot.bin",7,wrapper_hash,true},DataFile{"core.prx",3,base_hash,true},DataFile{"asset.bin",3,base_hash,false}};
  const std::array<std::string_view,2> legacy{"CUSA09062-app","CUSA09062-patch"};
  const std::array<std::string_view,3> base_forbidden{"CUSA09062-app","CUSA09062-patch","patch.bin"};
  const std::array variants{DataVariant{"update-102","01.02","merged-patch","eboot.bin",update_files,legacy},
                           DataVariant{"base","01.00","base","eboot.bin",base_files,base_forbidden},
                           DataVariant{"base-self","01.00","base","eboot.bin",wrapped_files,base_forbidden}};
  Game game{"fixture","Fixture","ps4","game-data/fixture","runtime/fake.exe",true,false,update_files,{}};
  game.forbidden_files=legacy;game.variants=variants;
  auto inspect=[&](CheckLevel level=CheckLevel::Full){return Inspect(game,fixture.root,source,level);};
  Write(source/"eboot.bin");Write(source/"core.prx");Write(source/"asset.bin");
  const auto base=inspect();
  Require(base.state=="ready" && base.variant=="base" && base.version=="01.00" && base.layout=="base" &&
          base.files_checked==3 && base.hashes_checked==4,"base data selects its own complete hash manifest");
  Require(IdentifyDataVariant(game,source)==&variants[1] && DataFiles(game,"base").size()==3,"preparation can bind the identified base manifest");
  Write(source/"eboot.bin","wrapped");
  Require(inspect().state=="ready"&&inspect().variant=="base-self"&&inspect().version=="01.00","wrapped base selects its own full manifest");
  Require(inspect(CheckLevel::Quick).variant=="base-self","quick check recognizes wrapped base by raw identity");
  Write(source/"core.prx","def");
  Require(inspect().state=="unsupported_version","wrapped base rejects mixed program hashes");
  Write(source/"core.prx");Write(source/"patch.bin","def");
  Require(inspect().state=="unsupported_version","wrapped base rejects update remnants");
  fs::remove(source/"patch.bin");Write(source/"eboot.bin");
  Write(source/"patch.bin","def");
  Require(inspect().state=="unsupported_version","base executable with leftover patch resources is rejected");
  Write(source/"eboot.bin","def");
  Require(inspect().state=="unsupported_version" && inspect().version=="01.02","mixed base module and updated entry cannot validate as either version");
  Write(source/"core.prx","def");
  Require(inspect().state=="ready" && inspect().variant=="update-102" && inspect().files_checked==4,"complete overlaid data selects the updated manifest");
  fs::remove(source/"patch.bin");
  Require(inspect().state=="incomplete_data" && inspect().variant=="update-102","an updated program cannot fall back to a base manifest when a patch file is missing");
  Write(source/"eboot.bin","xyz");
  Require(inspect(CheckLevel::Quick).state=="unsupported_version" && inspect(CheckLevel::Quick).variant.empty(),"unknown same-sized program is rejected even by the quick version selector");
  fs::remove_all(source);
  Write(source/"CUSA09062-app/eboot.bin");Write(source/"CUSA09062-patch/eboot.bin","def");
  Require(inspect().state=="unsupported_version" && inspect().candidate_roots.empty(),"legacy dual-root data is rejected instead of silently selected or nested-imported");
  Reject([&] {DataFiles(game,"unknown");},"unknown variant used as primary manifest");
}
void Ps4ProgramChecks(Fixture& fixture) {
  const auto set=[](std::vector<uint8_t>& bytes,size_t offset,uint64_t value,unsigned length) {
    for(unsigned index=0;index<length;++index)bytes[offset+index]=uint8_t(value>>(8*index));
  };
  std::vector<uint8_t> elf(264);
  const std::array<uint8_t,7> magic{0x7f,'E','L','F',2,1,1};
  std::ranges::copy(magic,elf.begin());
  set(elf,16,0xfe10,2);set(elf,18,62,2);set(elf,20,1,4);
  set(elf,24,0x10000,8);set(elf,32,64,8);set(elf,52,64,2);set(elf,54,56,2);set(elf,56,1,2);
  set(elf,64,1,4);set(elf,68,5,4);set(elf,72,256,8);set(elf,80,0x10000,8);
  set(elf,96,8,8);set(elf,104,8,8);set(elf,112,0x1000,8);
  elf[256]=0xc3;
  std::vector<uint8_t> self(216);
  const std::array<uint8_t,10> self_header{0x4f,0x15,0x3d,0x1d,0,1,1,0x12,1,1};
  std::ranges::copy(self_header,self.begin());
  set(self,12,192,2);set(self,14,16,2);set(self,16,self.size(),8);set(self,24,1,2);
  set(self,32,0x800,8);set(self,40,208,8);set(self,48,8,8);set(self,56,8,8);
  std::copy_n(elf.begin(),120,self.begin()+64);
  std::copy_n(elf.begin()+256,8,self.begin()+208);
  const auto fingerprint=ps4::ProgramFingerprint(elf);
  Require(!fingerprint.empty() && ps4::ProgramFingerprint(self)==fingerprint && ps4::PlainSelfElf(self)==elf,
          "Plain SELF and ELF did not share the same program identity");
  auto sectioned=elf;
  set(sectioned,40,sectioned.size(),8);set(sectioned,58,64,2);set(sectioned,60,1,2);
  sectioned.resize(328);
  Require(ps4::ProgramFingerprint(sectioned)==fingerprint,"ELF section metadata affected program identity");
  auto changed=elf;changed[256]^=1;
  Require(ps4::ProgramFingerprint(changed)!=fingerprint,"Changed machine code retained a known identity");
  auto backport=elf;
  backport.resize(512);
  set(backport,56,4,2);
  const auto segment=[&](size_t index,uint32_t kind,uint32_t flags,size_t start,size_t length) {
    const auto at=64+56*index;
    set(backport,at,kind,4);set(backport,at+4,flags,4);set(backport,at+8,start,8);
    set(backport,at+32,length,8);set(backport,at+40,length,8);
  };
  segment(0,1,5,384,8);
  segment(1,1,6,416,48);
  segment(2,0x61000001,4,416,32);
  segment(3,0x6fffff01,4,496,10);
  set(backport,416,32,8);set(backport,424,0x4942524f,4);
  const std::array<uint8_t,10> note{9,'c','r','t','1',':',1,2,3,4};
  std::ranges::copy(note,backport.begin()+496);
  const auto original=ps4::ProgramFingerprint(backport);
  set(backport,432,0x4500101,4);set(backport,502,0x4500101,4);
  Require(!original.empty() && ps4::ProgramFingerprint(backport)==original,
          "Process and library SDK versions changed the game identity");
  for(const auto at:{384,437,456,497}) {
    auto modified=backport;modified[at]^=1;
    Require(ps4::ProgramFingerprint(modified)!=original,"A non-SDK change in the backport was ignored");
  }
  const auto sdk_protected=[&](size_t at) {
    auto modified=backport;modified[at]^=1;
    return ps4::ProgramFingerprint(modified)!=ps4::ProgramFingerprint(backport);
  };
  segment(2,0x61000002,4,416,48);
  set(backport,424,0x3c13f4bf,4);
  Require(!sdk_protected(432) && sdk_protected(456),
          "Module SDK marker and trailing libc data were not distinguished");
  for(const auto invalid_size:{16,49}) {
    set(backport,416,invalid_size,8);
    Require(sdk_protected(432),"An invalid module parameter length excluded bytes from the game identity");
  }
  set(backport,416,32,8);
  backport[501]='-';
  Require(sdk_protected(502),"Malformed library note omitted data from the fingerprint");
  segment(1,1,5,416,48);
  Require(sdk_protected(432),"Executable bytes described by a parameter segment were ignored");
  auto malformed=self;set(malformed,32,0x802,8);
  Require(ps4::ProgramFingerprint(malformed).empty(),"Encrypted SELF obtained a program identity");
  malformed=elf;set(malformed,72,0x7fffffff,8);
  Require(ps4::ProgramFingerprint(malformed).empty(),"Out-of-range segment obtained a program identity");

  const auto source=fixture.temporary/"ps4-programs";
  auto write_program=[&](std::string_view name,const auto& bytes) {
    Write(DataChild(source,name),{reinterpret_cast<const char*>(bytes.data()),bytes.size()});
  };
  write_program("eboot.bin",self);
  const auto container_hash=Sha256(source/"eboot.bin");
  Write(source/"assets.bin","abc");
  const auto asset_hash=Sha256(source/"assets.bin");
  const std::array files{
    DataFile{"eboot.bin",self.size(),container_hash,true,fingerprint},
    DataFile{"core.prx",self.size(),container_hash,true,fingerprint},
    DataFile{"assets.bin",3,asset_hash,false}};
  const std::array variants{DataVariant{"base","01.00","base","eboot.bin",files,{}}};
  Game game{"program-fixture","Fixture","ps4","game-data/program-fixture","runtime/fixture.exe",true,false,files,{}};
  game.variants=variants;
  const auto inspect=[&](CheckLevel level=CheckLevel::Full){return Inspect(game,fixture.root,source,level);};
  write_program("core.prx",self);
  Require(inspect().data_state==DataState::Verified,"Known raw containers ceased to verify");
  write_program("eboot.bin",sectioned);write_program("core.prx",elf);
  Require(inspect(CheckLevel::Quick).data_state==DataState::Unverified && inspect().data_state==DataState::Verified,
          "Known program with different container did not verify");
  write_program("core.prx",changed);
  Require(inspect().data_state==DataState::Unsupported,"Mixed or modified PRX accepted");
  fs::remove(source/"core.prx");
  Require(inspect().data_state==DataState::Incomplete,"Missing PRX accepted");
  write_program("core.prx",elf);Write(source/"assets.bin","def");
  Require(inspect().data_state==DataState::Incomplete,"Alternate program identity bypassed resource verification");
  write_program("eboot.bin",changed);
  Require(inspect(CheckLevel::Quick).data_state==DataState::Unsupported,"Unknown root ELF accepted");
  {
    kt::content::Sfo metadata;
    metadata.SetText("TITLE_ID","CUSA12345");
    metadata.SetText("CONTENT_ID","JP0000-CUSA12345_00-TESTAPP000000000");
    metadata.SetText("APP_VER","01.00");
    metadata.SetText("CATEGORY","gd");
    metadata.SetInteger("APP_TYPE",1);
    write_program("sce_sys/param.sfo",metadata.Serialize());
    const auto sfo_hash=Sha256(source/"sce_sys/param.sfo");
    const std::array semantic_files{files[0],files[1],files[2],
        DataFile{"sce_sys/param.sfo",metadata.Serialize().size(),sfo_hash,false}};
    const std::array source_a{semantic_files.back(), DataFile{"sce_sys/playgo-chunk.sha",5,"source-a",false}};
    const std::array source_b{semantic_files.back(), DataFile{"sce_sys/about/right.sprx",5,"source-b",false}};
    const std::array semantic_variants{
        DataVariant{"base","01.00","base","eboot.bin",semantic_files,{},
          "CUSA12345",source_a},
        DataVariant{"repack","01.00","base","eboot.bin",semantic_files,{},
          "CUSA12345",source_b}};
    game.variants=semantic_variants;
    write_program("eboot.bin",sectioned);
    Write(source/"assets.bin","abc");
    metadata.SetText("TITLE","Equivalent dump with a replaced display title");
    metadata.SetText("CONTENT_ID","JP2222-CUSA12345_00-EXPORT0000000000");
    write_program("sce_sys/param.sfo",metadata.Serialize());
    Write(source/"sce_sys/playgo-chunk.sha","unknown export");
    Require(inspect().data_state==DataState::Verified && inspect().variant=="base",
            "Known version without an exact export signature did not verify");
    fs::remove(source/"sce_sys/playgo-chunk.sha");
    Require(inspect().data_state==DataState::Verified,"Missing PlayGo export metadata blocked a known version");
    metadata.SetText("CATEGORY","gp");
    metadata.SetText("APP_VER","01.01");
    write_program("sce_sys/param.sfo",metadata.Serialize());
    const auto overlay=inspect();
    Require(overlay.data_state==DataState::Verified && overlay.version=="01.00",
            "Firmware overlay package revision replaced the known game version");
    metadata.SetText("APP_VER","XX.01");
    write_program("sce_sys/param.sfo",metadata.Serialize());
    Require(inspect().data_state==DataState::Unsupported,"Malformed overlay package revision accepted");
    metadata.SetText("CATEGORY","gd");
    metadata.SetText("APP_VER","01.05");
    write_program("sce_sys/param.sfo",metadata.Serialize());
    Require(inspect().data_state==DataState::Unsupported,"Wrong PS4 application version verified");
    metadata.SetText("APP_VER","01.00");
    metadata.SetText("TITLE_ID","CUSA12346");
    metadata.SetText("CONTENT_ID","JP2222-CUSA12346_00-EXPORT0000000000");
    write_program("sce_sys/param.sfo",metadata.Serialize());
    Require(inspect().data_state==DataState::Unsupported,"Wrong PS4 regional title verified");
    metadata.SetText("TITLE_ID","CUSA12345");
    metadata.SetText("CONTENT_ID","JP2222-CUSA12345_00-EXPORT0000000000");
    metadata.SetInteger("APP_TYPE",2);
    write_program("sce_sys/param.sfo",metadata.Serialize());
    Require(inspect().data_state==DataState::Unsupported,"Wrong PS4 application type verified");
    Write(source/"sce_sys/param.sfo","broken");
    Require(inspect().data_state==DataState::Incomplete,"Damaged SFO was treated as a different game version");
    fs::remove(source/"sce_sys/param.sfo");
    Require(inspect().data_state==DataState::Incomplete,"Missing SFO was treated as a different game version");
    game.variants=variants;
  }
  // Keep identifying the sources of already registered exports.
  Write(source/"sce_sys/param.sfo","pkg-a");const auto metadata_a=Sha256(source/"sce_sys/param.sfo");
  Write(source/"sce_sys/param.sfo","pkg-b");const auto metadata_b=Sha256(source/"sce_sys/param.sfo");
  write_program("eboot.bin",elf);const auto elf_hash=Sha256(source/"eboot.bin");
  const std::array alias_a{files[0],DataFile{"sce_sys/param.sfo",5,metadata_a,false}};
  const std::array alias_b{DataFile{"eboot.bin",elf.size(),elf_hash,true,fingerprint},DataFile{"sce_sys/param.sfo",5,metadata_b,false}};
  const std::array aliases{DataVariant{"package-a","01.00","base","eboot.bin",alias_a,{},{},std::span(alias_a).last(1)},
                          DataVariant{"package-b","01.00","base","eboot.bin",alias_b,{},{},std::span(alias_b).last(1)}};
  game.variants=aliases;
  Require(MatchRootProgram(game,elf.size(),elf_hash,fingerprint)==&aliases[1],"Exact root identity lost to ambiguous fingerprint");
  Require(!MatchRootProgram(game,sectioned.size(),{},fingerprint),"Ambiguous package selected by list order");
  write_program("eboot.bin",sectioned);
  Require(inspect().variant=="package-b" && inspect().data_state==DataState::Verified,"Rewrapped second package not selected by metadata");
  Write(source/"sce_sys/param.sfo","pkg-a");
  Require(inspect().variant=="package-a" && inspect().data_state==DataState::Verified,"Rewrapped first package not selected by metadata");
  Write(source/"sce_sys/param.sfo","pkg-x");
  Require(inspect().data_state==DataState::Unsupported,"Unrecognized package metadata guessed");
  Write(source/"sce_sys/param.sfo","pkg-a");
  Write(source/"sce_sys/playgo-chunk.sha","sha-a");const auto chunks_a=Sha256(source/"sce_sys/playgo-chunk.sha");
  Write(source/"sce_sys/playgo-chunk.sha","sha-b");const auto chunks_b=Sha256(source/"sce_sys/playgo-chunk.sha");
  const std::array shared_a{files[0],alias_a[1],files[2],DataFile{"sce_sys/playgo-chunk.sha",5,chunks_a,false}};
  const std::array shared_b{files[0],alias_a[1],files[2],DataFile{"sce_sys/playgo-chunk.sha",5,chunks_b,false}};
  const std::array export_a{shared_a[1], shared_a[3]};
  const std::array export_b{shared_b[1], shared_b[3]};
  const std::array shared{DataVariant{"original","01.00","base","eboot.bin",shared_a,{},{},export_a},
                         DataVariant{"pkg-extracted","01.00","base","eboot.bin",shared_b,{},{},export_b}};
  game.variants=shared;
  Write(source/"assets.bin","abc");write_program("eboot.bin",self);
  Require(!MatchRootProgram(game,self.size(),container_hash),"Shared canonical root guessed a package by catalogue order");
  Require(inspect().variant=="pkg-extracted" && inspect().data_state==DataState::Verified,
          "Same root and SFO did not select regenerated PlayGo metadata");
  Write(source/"sce_sys/playgo-chunk.sha","sha-a");
  Require(inspect().variant=="original" && inspect().data_state==DataState::Verified,"Original package identity regressed");
  write_program("eboot.bin",sectioned);
  Write(source/"sce_sys/playgo-chunk.sha","sha-b");
  Require(inspect().variant=="pkg-extracted" && inspect().data_state==DataState::Verified,
          "Equivalent wrapper lost the canonical program contract");
  Write(source/"assets.bin","def");
  Require(inspect().data_state==DataState::Incomplete,"Extracted metadata bypassed game resource validation");
  Write(source/"assets.bin","abc");
  Write(source/"sce_sys/playgo-chunk.sha","sha-x");
  Require(inspect(CheckLevel::Quick).data_state==DataState::Unsupported,"Unknown regenerated metadata was accepted");
  fs::remove(source/"sce_sys/playgo-chunk.sha");
  Require(inspect().data_state==DataState::Unsupported,"Missing package discriminator was accepted");
  Write(source/"sce_sys/playgo-chunk.sha","sha-b");write_program("eboot.bin",changed);
  Require(inspect().data_state==DataState::Unsupported,"Extracted metadata accepted changed game code");
  Write(source/"sce_sys/playgo-chunk.sha","sha-a");write_program("eboot.bin",self);
  Write(source/"sce_sys/about/right.sprx","right-a");const auto rights_a=Sha256(source/"sce_sys/about/right.sprx");
  Write(source/"sce_sys/about/right.sprx","right-b");const auto rights_b=Sha256(source/"sce_sys/about/right.sprx");
  const std::array rights_original{shared_a[0],shared_a[1],shared_a[2],shared_a[3],
                                 DataFile{"sce_sys/about/right.sprx",7,rights_a,false}};
  const std::array rights_dump{shared_a[0],shared_a[1],shared_a[2],shared_a[3],
                             DataFile{"sce_sys/about/right.sprx",7,rights_b,false}};
  const std::array rights_export_a{rights_original[1],rights_original[3],rights_original[4]};
  const std::array rights_export_b{rights_dump[1],rights_dump[3],rights_dump[4]};
  const std::array rights_variants{
      DataVariant{"original","01.00","base","eboot.bin",rights_original,{},{},rights_export_a},
      DataVariant{"base-store-dump","01.00","base","eboot.bin",rights_dump,{},{},rights_export_b}};
  game.variants=rights_variants;
  Require(inspect().variant=="base-store-dump" && inspect().data_state==DataState::Verified,
          "Identical programs, SFO and PlayGo failed to select original store-dump metadata");
  Write(source/"sce_sys/about/right.sprx","right-a");
  Require(inspect().variant=="original" && inspect().data_state==DataState::Verified,
          "Store-dump alternative displaced the original package");
  Write(source/"sce_sys/about/right.sprx","right-x");
  Require(inspect().data_state==DataState::Unsupported,"Unknown rights metadata selected a package");
  fs::remove(source/"sce_sys/about/right.sprx");
  Require(inspect().data_state==DataState::Unsupported,"Missing rights discriminator selected a package");
  const auto iso=fixture.temporary/"ps4-disc/sample.ISO";
  Write(iso,"authored fixture");
  for(const auto& path:{iso,iso.parent_path()}) {
    const auto report=Inspect(game,fixture.root,path,CheckLevel::Quick);
    Require(report.data_state==DataState::RawDisc && report.disc_image==iso &&
            report.reason.find("decrypted game folder")!=std::string::npos,"PS4 raw disc did not direct player to decrypted folder");
  }
}
void BootReadChecks() {
    using Wake = sdoj::performance::ReplayWake;
    Wake wake;
    Wake::Window window;
    std::uint32_t delay = 10;
    Require(!wake.Wake(window,1,delay) && delay==10,"SDOJ normal worker timing");
    wake.Start(1);
    Require(!wake.Wake(window,2,delay) && delay==10,"SDOJ ignores other workers");
    Require(!wake.ServiceUntil(Wake::Clock::now()),"SDOJ expired frame budget");
    bool served = false;
    std::thread worker([&] {
        const auto end = Wake::Clock::now() + std::chrono::seconds(2);
        while (!served && Wake::Clock::now() < end) {
            delay = 10;
            if (wake.Wake(window,1,delay)) served = wake.Done(window,1);
        }
    });
    const bool signalled = wake.ServiceUntil(Wake::Clock::now()+std::chrono::seconds(2));
    worker.join();
    wake.Stop();
    Require(served && signalled && !wake.Wake(window,1,delay) && !window.object,
            "SDOJ service handshake and return to normal scheduling");
    sdoj::performance::BootRead boot;
    const auto system=[](unsigned offset) { return offset==7088 ? 17 : offset==7112 ? 6 : 0; };
    const auto replay=[](unsigned offset) {
        switch(offset) {
        case 7088: return 101;
        case 7144: return 2;
        case 7152: return 10;
        case 7164: return 20;
        case 7168: return 4;
        default: return 0;
        }
    };
    Require(!boot.System(1,180,system),"SDOJ original timing by default");
    boot.Configure(true);
    Require(!boot.Replay(1,180,replay),"SDOJ new profile preserves timing");
    Require(!boot.System(1,179,system) && boot.System(1,180,system),"SDOJ initial read only");
    Require(!boot.System(1,180,system) && boot.Replay(1,180,replay) &&
            !boot.Replay(1,180,replay),"SDOJ only one startup scan");
    using Step = sdoj::performance::BootRead::Step;
    auto change = [&](unsigned field, int value) {
        return boot.AfterCheck(1,[&](unsigned o){return o==field ? value : replay(o);});
    };
    Require(boot.AfterCheck(1,replay)==Step::Poll && change(7152,0)==Step::Dispatch,
            "SDOJ replay poll and dispatch");
    for (const auto field : {7148u,8232u,7152u,7156u,7160u})
        Require(change(field,100)==Step::NextFrame,"SDOJ waits on timers, busy or unexpected slots");
    Require(change(7088,5)==Step::Stop && boot.AfterCheck(1,replay)==Step::Stop,
            "SDOJ stops batching when the notice changes");
    boot.Configure(true);
    Require(boot.System(1,180,system) && !boot.Replay(2,180,replay),"SDOJ different save context");
    boot.Configure(true);
    Require(boot.System(1,180,system) &&
            !boot.Replay(1,180,[&](unsigned o){return o==7160 ? 1 : replay(o);}),
            "SDOJ later slot keeps its timing");
    boot.Configure(true);
    Require(!boot.System(1,180,[](unsigned){return 0;}) && !boot.Replay(1,180,replay),
            "SDOJ unknown workflow preserves timing");
}
void SaveReadDelayChecks() {
    BootReadChecks();
    using namespace rex::system;
    constexpr auto save=XContentType::kSavedGame;
    static_assert(DeferredDelayMs(ContentListWork(save),true)==16);
    static_assert(DeferredDelayMs(ContentOpenWork(save,0x103),true)==16);
    static_assert(DeferredDelayMs(ContentListWork(XContentType::kMarketplaceContent),true)==100);
    static_assert(DeferredDelayMs(ContentOpenWork(XContentType::kMarketplaceContent,3),true)==100);
    static_assert(DeferredDelayMs(ContentListWork(save),false)==100);
    for(unsigned mode=0;mode<16;++mode) {
        Require(DeferredDelayMs(ContentOpenWork(save,mode),true)==(mode==3?16u:100u),"Save disposition delay");
        Require(DeferredDelayMs(ContentOpenWork(save,mode),false)==100,"Original save delay");
    }
    Require(!ParseSettings(DefaultConfig(),"ketsui").ps4_fast_startup,"PS4 normal startup by default");
    const auto ps4=Ini::Parse("[ps4]\nfast_startup=true\n[game.ketsui.ps4]\nfast_startup=false\n");
    Require(ResolveSharedSettings(ps4).ps4_fast_startup && !ResolveSettings(ps4,"ketsui").ps4_fast_startup,
            "PS4 startup override");
    Reject([]{ ParseSettings("[ps4]\nfast_startup=invalid\n","garegga"); },"Invalid startup option");
    constexpr auto index="/app0/ps4data_info.psb.m";
    for (auto game : {"ketsui","garegga","esprade","feveron","daioujou"}) {
        kt::StartupLoad load;
        load.Configure(game);
        Require(!load.Active(),"No acceleration before index");
        load.Opened(index,0);
        load.Mount("0008-0000",1);
        load.Opened("/app0/ps4data_body.bin",800);
        Require(load.ActiveAt(1300),"System read during loading");
        load.Mount("0013-0000",1,1300);
        const bool slots = std::string_view(game)=="ketsui" || std::string_view(game)=="esprade";
        Require(load.ActiveAt(1301)==slots,"Only verified save prefixes remain accelerated");
        load.Mount("0015-0002",1,1310);
        load.Opened(index,1400);
        Require(!load.ActiveAt(1401),"No restart on reopening resource pack");
    }
    for (auto game : {"ketsui","esprade"}) {
        kt::StartupLoad slots,timeout,creation;
        for (auto* load : {&slots,&timeout,&creation}) {
            load->Configure(game);
            load->Opened(index,1);
            load->Mount("0008-0000",1,5);
            load->Mount("0013-0000",1,20);
        }
        Require(timeout.ActiveAt(219) && !timeout.ActiveAt(220),"Slot phase timeout");
        creation.Mount("0014-0001",6,25);
        Require(!creation.ActiveAt(26),"Write ends slot acceleration");
        for (auto slot : {"0014-0001","0015-0002","0016-0003","0017-0004"}) slots.Mount(slot,1,30);
        if (std::string_view(game)=="ketsui") {
            for (auto slot : {"0018-0005","0019-0000","0020-0001","0021-0002","0022-0003"}) slots.Mount(slot,1,40);
            Require(slots.ActiveAt(41),"Ketsui prefix");
            slots.Mount("0023-0004",1,50);
        } else {
            for (auto slot : {"0018-0000","0019-0001","0020-0002","0021-0003"}) slots.Mount(slot,1,40);
            Require(slots.ActiveAt(41),"ESP prefix");
            slots.Mount("0022-0004",1,50);
        }
        Require(!slots.ActiveAt(51),"Normal timing before last read");
    }
    kt::StartupLoad idle,write,unknown,limit;
    idle.Configure("esprade"); write.Configure("feveron"); unknown.Configure("other"); limit.Configure("ketsui");
    for (auto* load : {&idle,&write,&unknown,&limit}) load->Opened(index,0);
    write.Mount("0008-0000",6);
    limit.Opened("/app0/ps4data_patch_body.bin",14900);
    Require(!idle.ActiveAt(900) && !write.ActiveAt(1) && !unknown.ActiveAt(1) && !limit.ActiveAt(15000),
            "Idle, creation, unknown games and long loads use normal speed");
    using Intro=rex::input::IntroPacing;
    using Change=Intro::Change;
    Require(!ParseSettings(DefaultConfig(),"guwange").xbox360_fast_intro,"Default logo timing");
    const auto logos=Ini::Parse("[xbox360_intro]\nenabled=true\n[game.espgaluda2.xbox360_intro]\nenabled=false\n");
    Require(ResolveSettings(logos,"futari").xbox360_fast_intro &&
            !ResolveSettings(logos,"espgaluda2").xbox360_fast_intro &&
            !ResolveSettings(logos,"futari").fast_save_reads,"Logo timing overrides and independent storage");
    Reject([]{ ParseSettings("[xbox360_intro]\nenabled=3\n","futari"); },"Invalid logo timing");
    for (int budget : {230,235,575}) {
        Intro intro;
        Require(intro.Advance(10,0,budget,false,false,1)==Change::None &&
                intro.Advance(20,100,budget,true,false,1)==Change::None &&
                intro.Advance(43,483,budget,true,false,1)==Change::None,"Wait for controller initialization");
        Require(intro.Advance(44,500,budget,true,false,1)==Change::Start &&
                intro.Advance(45,502,budget,true,false,Intro::speed)==Change::None,"Logo acceleration begins once");
        Require(intro.Advance(20+budget,1800,budget,true,false,Intro::speed)==Change::Restore &&
                intro.Advance(21+budget,1820,budget,true,false,1)==Change::None,"Normal title timing");
    }
    Intro disabled,held,late,custom,interrupted,expired;
    disabled.Advance(1,0,0,true,false,1);
    held.Advance(1,0,230,true,true,1);
    late.Advance(121,0,230,true,false,1);
    custom.Advance(1,0,230,true,false,2);
    custom.Advance(25,400,230,true,false,2);
    Require(disabled.done() && held.done() && late.done() && custom.done(),"Keep normal, late or custom startup untouched");
    for(auto* intro:{&interrupted,&expired}) {
        intro->Advance(1,0,230,true,false,1);
        intro->Advance(25,400,230,true,false,1);
    }
    Require(interrupted.Advance(26,402,230,true,true,Intro::speed)==Change::Restore &&
            expired.Advance(26,2400,230,true,false,Intro::speed)==Change::Restore,"Input and timeout restore pacing");
    Require(!ParseSettings(DefaultConfig(),"sdoj").fast_save_reads,"Original timing by default");
    const auto overrides=Ini::Parse("[xbox360]\nfast_save_reads=true\n[game.futari.xbox360]\nfast_save_reads=false\n");
    Require(ResolveSharedSettings(overrides).fast_save_reads &&
            ResolveSettings(overrides,"espgaluda2").fast_save_reads &&
            !ResolveSettings(overrides,"futari").fast_save_reads,"Save delay overrides");
    Reject([]{ ParseSettings("[xbox360]\nfast_save_reads=invalid\n","guwange"); },"Invalid save delay");
}
void SettingsChecks(Fixture& fixture) {
    const auto install = fixture.temporary/"amd-edition";
    fs::create_directories(install/"runtime");
    const std::string legacy = "[community]\nnickname=Player\n";
    Require(WithPackageDisplayDefaults(install,legacy)==legacy,"Missing release preset changed settings");
    std::ofstream(install/"runtime/display-defaults.ini") << "[display]\namd_anti_lag=true\n";
    for (const auto& game : Catalogue()) {
        Require(!ParseSettings(DefaultConfig(),game.id).amd_anti_lag,"AMD pacing default must be off");
        Require(ParseSettings(WithPackageDisplayDefaults(install,legacy),game.id).amd_anti_lag,"AMD preset not applied");
        const std::string off="[display]\namd_anti_lag=false\n";
        Require(WithPackageDisplayDefaults(install,off)==off,"Explicit AMD opt-out lost");
    }
    Reject([] { ParseSettings("[display]\namd_anti_lag=invalid\n","futari"); },"Invalid AMD setting accepted");
    for (const auto id:{"ketsui","daioujou","esprade","feveron"}) {
        Require(ParseSettings("",id).neo && ParseSettings(DefaultConfig(),id).neo,"NEO defaults differ from template");
        const auto section="[game."+std::string(id)+"]\nneo=";
        Require(!ParseSettings(section+"false",id).neo && ParseSettings(section+"TRUE",id).neo,"NEO per-title opt-out");
        Reject([&]{ParseSettings(section+"1",id);},"Invalid NEO selection accepted");
        Require(ParseSettings(section+"bad","futari").neo,"Other title interpreted NEO setting");
    }
    Require(ParseSettings("[game.ketsui]\nneo=false\n[game.esprade]\nneo=true\n","esprade").neo,
            "NEO selection leaked between titles");
    const auto guwange=ParseSettings("","guwange");
    const auto guwange_template=ParseSettings(DefaultConfig(),"guwange");
    for (std::size_t n=0;n<kRightStickButtons.size();++n) {
        Require(guwange.keyboard_right_stick[n].keys==guwange_template.keyboard_right_stick[n].keys,
                "Guwange right-stick template/default mismatch");
        Require(ParseSettings(DefaultConfig(),"futari").keyboard_right_stick[n].keys.empty(),
                "Guwange axes leaked into another title");
    }
    Require(ParseSettings("[game.guwange.keyboard]\nright_stick_up=Numpad8,O\nright_stick_down=none\n","guwange")
                .keyboard_right_stick[0].keys.size()==2,"Guwange right-stick override");
    for (const auto* text:{"[game.guwange.keyboard]\nright_stick_up=Z\n",
            "[game.guwange.keyboard]\nright_stick_up=L\n",
            "[game.guwange.keyboard]\nright_stick_up=F8\n",
            "[keyboard]\nright_stick_up=I\n"})
        Reject([&] {ParseSettings(text,"guwange");},"Invalid/conflicting right-stick binding accepted");
    Require(ResolveSharedSettings(Ini::Parse(DefaultConfig())).keyboard_right_stick[0].keys.empty(),
            "Shared preferences unexpectedly enable title axes");
    Require(ParseSettings("", "sdoj").sdoj_frame_delay == 0, "Missing Frame Delay defaults to the low-latency path");
    Require(ParseSettings(DefaultConfig(), "sdoj").sdoj_frame_delay == 0,
            "Frame Delay template differs from the built-in default");
    for (unsigned mode : {0u, 1u, 2u, 3u})
        Require(ParseSettings("[game.sdoj]\nframe_delay="+std::to_string(mode), "sdoj").sdoj_frame_delay == mode,
                "SDOJ frame delay integer selection");
    for (const auto* value : {"4", "-1", "2V", "balanced", "2.0", "2junk", ""})
        Reject([&] { ParseSettings(std::string("[game.sdoj]\nframe_delay=")+value, "sdoj"); },
               "Invalid SDOJ frame delay accepted");
    Require(ParseSettings("[game.sdoj]\nframe_delay=bad", "futari").sdoj_frame_delay == 0,
            "Another game interpreted SDOJ frame delay");
    Require(!ParseSettings(DefaultConfig(), "guwange").guwange_japanese &&
            !ParseSettings("[collection]\nlanguage=ja\n", "guwange").guwange_japanese,
            "Guwange defaults to English independently of launcher language");
    Require(ParseSettings("[game.guwange]\nlanguage=ja\n", "guwange").guwange_japanese &&
            !ParseSettings("[game.guwange]\nlanguage=en\n", "guwange").guwange_japanese &&
            !ParseSettings("[game.guwange]\nlanguage=ja\n", "futari").guwange_japanese,
            "Guwange language is scoped to its game settings");
    Reject([]{ ParseSettings("[game.guwange]\nlanguage=other\n","guwange"); },"Invalid Guwange language");
    Require(ParseSettings(DefaultConfig(), "guwange").guwange_post_swap_wait, "Guwange defaults to 0V");
    Require(ParseSettings("[game.guwange]\nframe_delay=0", "guwange").guwange_post_swap_wait, "Guwange accepts 0V");
    Require(ParseSettings("", "guwange").guwange_post_swap_wait, "Missing Guwange setting defaults to 0V");
    Require(!ParseSettings("[game.guwange]\nframe_delay=2", "guwange").guwange_post_swap_wait, "Guwange 2 restores original timing");
    Require(!ParseSettings("[game.guwange]\nframe_delay=original", "guwange").guwange_post_swap_wait, "Preserve explicit Guwange original timing");
    Reject([&] { ParseSettings("[game.guwange]\nframe_delay=1", "guwange"); }, "Unsupported Guwange delay accepted");
    Require(ParseSettings("", "espgaluda2").g2_frame_delay == 0, "G2 missing Frame Delay selects low latency");
    Require(ParseSettings(DefaultConfig(), "espgaluda2").g2_frame_delay == 0, "G2 default template");
    for (unsigned mode : {0u, 1u, 2u})
        Require(ParseSettings("[game.espgaluda2]\nframe_delay="+std::to_string(mode), "espgaluda2").g2_frame_delay == mode,
                "G2 frame delay integer selection");
    for (const auto* value : {"3", "-1", "1V", "low", "1.0", "1junk", ""})
        Reject([&] {ParseSettings(std::string("[game.espgaluda2]\nframe_delay=")+value,"espgaluda2");},
               "Invalid G2 frame delay accepted");
    Require(ParseSettings("[game.espgaluda2]\nframe_delay=bad", "futari").g2_frame_delay == 0,
            "Another game interpreted G2 frame delay");
    Require(ResolveSharedSettings(Ini::Parse("[game.espgaluda2]\nframe_delay=bad")).g2_frame_delay == 0,
            "Shared preferences interpreted G2 frame delay");
    auto parse=[](std::string_view text) { return ParseSettings(text,"espgaluda2"); };
    const auto defaults=parse("");
    const auto documented=parse(DefaultConfig());
    Require(!defaults.fullscreen && !defaults.vsync && defaults.gamepad_enabled && defaults.community_enabled &&
            defaults.volume==1 && defaults.deadzone==0.20 && defaults.nickname=="Player" &&
            defaults.endpoint=="https://xiaolu.life/cave/api/v1", "Common built-in defaults");
    Require(!documented.vsync && parse("[display]\nvsync=true\n").vsync,
            "Low-latency defaults changed an explicit synchronization preference");
    for (size_t n=0; n<kButtons.size(); ++n)
        Require(defaults.keyboard[n].keys==documented.keyboard[n].keys,"Template/button mapping differs");
    Require(parse("\xef\xbb\xbf[DISPLAY]\r\nfullscreen=TRUE\r\n").fullscreen,"Settings BOM/case/CRLF");
    auto multiple=parse("[keyboard]\nsouth=Z,Numpad0\nl3=none\n");
    Require(multiple.keyboard[4].keys.size()==2 && multiple.keyboard[14].keys.empty(),"Multiple keys/disabled binding");
    Require(parse("[community]\nnickname=大佐\n").nickname=="大佐","UTF-8 nickname");
    Require(parse("[audio]\nvolume=0\n[gamepad]\ndeadzone=0\nenabled=false\n").volume==0,"Numeric zero");
    Require(!defaults.swap_players &&
            parse("[gamepad]\nswap_players=true\n").swap_players &&
            !parse("[gamepad]\nswap_players=true\n[game.espgaluda2.gamepad]\nswap_players=false\n").swap_players,
            "Controller player order inherits and supports a per-game override");
    auto overrides=parse("[display]\nfullscreen=true\nvsync=false\n[audio]\nvolume=.5\n"
                         "[game.espgaluda2.display]\nfullscreen=false\n"
                         "[game.espgaluda2.keyboard]\nsouth=Numpad0\n"
                         "[game.futari.display]\nfullscreen=not-a-boolean\n"
                         "[game.ketsui]\ndata_dir=\n");
    Require(!overrides.fullscreen && !overrides.vsync && overrides.volume==.5 && overrides.keyboard[4].keys[0]==96,
            "Public inheritance and selected-game override");
    Reject([&] { ParseSettings("[game.futari.display]\nfullscreen=bad\n","futari"); },"Selected-game error ignored");
    Reject([&] { parse("[display]\nfullscreen=bad\n[game.espgaluda2.display]\nfullscreen=true\n"); },
           "Override hid malformed public value");
    Require(KeyCode("Enter")==KeyCode("Return") && KeyCode("z")==90 && !KeyCode("Mouse5"),"Key aliases");
    for (const auto* text : {
        "[display]\nfullscreen=1", "[display]\nfullscreen=true ; inline", "[display]\noops=1",
        "[gamepad]\ndeadzone=nan", "[gamepad]\ndeadzone=inf", "[gamepad]\ndeadzone=1",
        "[gamepad]\ndeadzone=-.01", "[audio]\nvolume=1.1", "[audio]\nvolume=0garbage",
        "[keyboard]\nsouth=", "[keyboard]\nsouth=Z,", "[keyboard]\nsouth=Z,z",
        "[keyboard]\nstart=Enter,Return", "[keyboard]\nsouth=F8", "[keyboard]\nsouth=F11",
        "[keyboard]\nsouth=Backtick", "[keyboard]\nsouth=none,Z", "[keyboard]\nsouth=Unknown",
        "[keyboard]\nsouth=X", "[keyboard]\nwest=Z", "[keyboard]\nshot=Z", "[logging]\nlevel=quiet",
        "[community]\nnickname=", "[community]\nendpoint=ftp://example.org", "[community]\nendpoint=https://bad host"})
        Reject([&] { parse(text); },"Invalid setting accepted");
    Reject([&] { parse(std::string("[community]\nnickname=")+char(0xff)); },"Invalid setting UTF-8");
    Reject([&] { parse(std::string(1024*1024+1,' ')); },"Unbounded config accepted");
    Require(!ValidUtf8(std::string("x\0y",3)) && !ValidUtf8("\xC0\x80") && !ValidUtf8("\xED\xA0\x80") &&
            !ValidUtf8("\xF4\x90\x80\x80") && !ValidUtf8("\xE2\x82") && ValidUtf8("\xF0\x9F\x8E\xAE"),"UTF-8 bounds");
    const auto path=EnsureConfig(fixture.root);
    Require(path==fixture.root/"user-data/config.ini" && LoadSettings(path,"espgaluda2").nickname=="Player","First-launch configuration");
    Require(LoadSettings(path,"sdoj").sdoj_frame_delay==0,"New configuration did not select 0V");
    Require(LoadSettings(path,"espgaluda2").g2_frame_delay==0,"New G2 configuration did not select 0V");
    Write(path,"; preserve comments and future fields\n[future]\nextra=unchanged\n[community]\nnickname=友人\n");
    const auto hash=Sha256(path);
    EnsureConfig(fixture.root);
    Require(Sha256(path)==hash && LoadSettings(path,"espgaluda2").nickname=="友人","Existing configuration was overwritten");
}
void MigrationChecks() {
    Fixture fixture;
    const auto legacy=fixture.root/"config.ini",current=fixture.root/"user-data/config.ini";
    const std::string before="\xef\xbb\xbf; preserved bytes\r\n[collection]\r\nlanguage=ja\r\n"
        "[community]\r\nnickname=友人\r\n[game.futari]\r\ndata_dir=game-data/futari\r\n"
        "[game.futari.display]\r\nfullscreen=true\r\n[keyboard]\r\nsouth=Numpad0\r\n[future]\r\ncustom=keep\r\n";
    Write(legacy,before);
    Require(ConfigPath(fixture.root)==legacy && !fs::exists(current),"Read-only lookup migrated config");
    Require(EnsureConfig(fixture.root)==current && !fs::exists(legacy),"Legacy config was not moved");
    Require(Ini::ReadText(current)==before,"Migration changed original config bytes");
    const auto ini=Ini::Load(current);
    Require(ResolveSettings(ini,"sdoj").sdoj_frame_delay==0,"Legacy config without Frame Delay did not select 0V");
    Require(ResolveSettings(ini,"espgaluda2").g2_frame_delay==0,"Legacy G2 config without Frame Delay did not select 0V");
    Require(ResolveSettings(ini,"futari").nickname=="友人" && ResolveSettings(ini,"futari").fullscreen &&
            ResolveSettings(ini,"futari").keyboard[4].keys[0]==96 &&
            Paths(fixture.root,"futari",ini.DataDirectory(FindGame("futari"))).data==fixture.root/"game-data/futari",
            "Migration changed settings or relative data root");
    Write(legacy,"[community]\nnickname=Obsolete\n");
    Require(ConfigPath(fixture.root)==current && EnsureConfig(fixture.root)==current && Ini::ReadText(current)==before,
            "Legacy config overwrote new configuration");
    Write(current,"[collection]\nconfig_version=99\n");
    Reject([&]{Ini::Load(ConfigPath(fixture.root));},"Invalid current configuration fell back to legacy");
    for (unsigned mode : {0u,1u,2u,3u}) {
        Fixture explicit_mode;
        const auto old=explicit_mode.root/"config.ini";
        const std::string text="; preserve explicit preference\r\n[game.sdoj]\r\nframe_delay = "+std::to_string(mode)+"\r\n";
        Write(old,text);
        const auto migrated=EnsureConfig(explicit_mode.root);
        Require(Ini::ReadText(migrated)==text && LoadSettings(migrated,"sdoj").sdoj_frame_delay==mode,
                "Migration replaced an explicit Frame Delay preference");
    }
    for (unsigned mode : {0u,1u,2u}) {
        Fixture explicit_g2;
        const std::string text="; preserve explicit G2 preference\r\n[game.espgaluda2]\r\nframe_delay = "+std::to_string(mode)+"\r\n";
        Write(explicit_g2.root/"config.ini",text);
        const auto migrated=EnsureConfig(explicit_g2.root);
        Require(Ini::ReadText(migrated)==text && LoadSettings(migrated,"espgaluda2").g2_frame_delay==mode,
                "Migration replaced an explicit G2 Frame Delay preference");
        Require(EnsureConfig(explicit_g2.root)==migrated && Ini::ReadText(migrated)==text &&
                LoadSettings(migrated,"espgaluda2").g2_frame_delay==mode,
                "Existing G2 Frame Delay preference changed after reopening");
    }
}
void DisplaySelectionChecks(Fixture& fixture) {
    Require(FitClientExtent({1920,1080},1280,720)==ClientExtent{1280,720},"Window fitting must preserve aspect");
    Require(FitClientExtent({1280,720},4000,2000)==ClientExtent{1280,720},"Window fitting must not upscale a preset");
    const auto small=FitClientExtent({1920,1080},1330,700);
    Require(small.width==1244 && small.height==700,"Small/high-DPI desktop work area fitting");
    Reject([&]{FitClientExtent({0,720},1280,720);},"Zero window extent accepted");
    {
        struct PhysicalWindow {
            DPI_AWARENESS_CONTEXT previous=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            HWND window=CreateWindowExW(0,L"STATIC",L"EVAC hidden display-size check",WS_OVERLAPPEDWINDOW,
                0,0,100,100,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            ~PhysicalWindow(){if(window)DestroyWindow(window);if(previous)SetThreadDpiAwarenessContext(previous);}
        } hidden;
        Require(hidden.previous && hidden.window,"Cannot create hidden physical-pixel sizing fixture");
        for(const ClientExtent requested:std::array{ClientExtent{640,360},ClientExtent{960,540},ClientExtent{1920,1080},ClientExtent{7680,4320}}) {
            FitGameWindow(hidden.window,requested.width,requested.height);
            RECT client{},outer{};MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
            Require(GetClientRect(hidden.window,&client) && GetWindowRect(hidden.window,&outer) &&
                GetMonitorInfoW(MonitorFromWindow(hidden.window,MONITOR_DEFAULTTONEAREST),&monitor),"Cannot inspect fitted game window");
            Require(client.right>0 && client.bottom>0 && unsigned(client.right)<=requested.width && unsigned(client.bottom)<=requested.height,
                "Actual client was enlarged or empty after fitting");
            Require(std::abs(double(client.right)/client.bottom-double(requested.width)/requested.height)<.01,
                "Actual fitted window lost the selected aspect ratio");
            Require(outer.left>=monitor.rcWork.left && outer.top>=monitor.rcWork.top && outer.right<=monitor.rcWork.right && outer.bottom<=monitor.rcWork.bottom,
                "Actual fitted window exceeds the monitor work area");
            if(requested.width<=960)Require(client.right==LONG(requested.width) && client.bottom==LONG(requested.height),
                "Window preset was scaled again by desktop DPI");
        }
    }
    const auto config=EnsureConfig(fixture.root);
    const auto legacy=ParseSettings("[display]\nfullscreen=true\n","ketsui");
    Require(legacy.fullscreen && legacy.window_width==1280 && legacy.window_height==720,"Legacy fullscreen migrates without size keys");
    for(const auto* text:{"window_width=0","window_width=-640","window_width=7681","window_height=0",
                         "window_height=4321","window_width=1e3","window_height=720tail"})
        Reject([&]{ParseSettings(std::string("[display]\n")+text,"ketsui");},"Invalid display dimensions accepted");
    for(const auto& display:kWindowSelections) {
        const std::string before="; keep\r\n[display]\r\nfullscreen=true\r\n[community]\r\nnickname=Keep\r\n"
            "[game.futari.display]\r\nfullscreen=true\r\nwindow_width=800\r\nwindow_height=600\r\n[future]\r\nx=kept\r\n";
        Write(config,before);SaveSharedDisplay(fixture.root,before,display);
        const auto saved=Ini::ReadText(config);const auto ini=Ini::Parse(saved);
        for(const auto id:{"ketsui","daioujou","esprade","feveron","espgaluda2","sdoj","guwange"}) {
            const auto settings=ResolveSettings(ini,id);
            Require(!settings.fullscreen && settings.window_width==display.width && settings.window_height==display.height &&
                    settings.nickname=="Keep","Display preference not inherited by a runtime");
        }
        const auto own=ResolveSettings(ini,"futari");
        Require(own.fullscreen && own.window_width==800 && own.window_height==600,"Display save changed an explicit override");
        Require(saved.find("x=kept\r\n")!=saved.npos,"Display save changed unrelated config");
        Reject([&]{SaveSharedDisplay(fixture.root,before,{true,1280,720});},"Stale display form overwrote config");
        Reject([&]{SaveSharedDisplay(fixture.root,saved,{false,0,720});},"Invalid size was saved");
        Require(Ini::ReadText(config)==saved,"Invalid display edit changed config");
        SaveSharedPreferences(fixture.root,saved,true,"Renamed");
        const auto renamed=ResolveSharedSettings(Ini::Load(config));
        Require(renamed.fullscreen && renamed.window_width==display.width && renamed.nickname=="Renamed","Nickname edit lost selected size");
        const auto current=Ini::ReadText(config);
        SaveSharedPreferences(fixture.root,current,DisplaySelection{false,1234,696},"Custom");
        const auto custom=ResolveSharedSettings(Ini::Load(config));
        Require(custom.window_width==1234 && custom.window_height==696 && custom.nickname=="Custom","Custom physical size not retained");
    }
}
void PreferenceChecks(Fixture& fixture) {
    const auto config=EnsureConfig(fixture.root);
    const std::string before="\xef\xbb\xbf; keep this comment\r\n[Collection]\r\nconfig_version = 1\r\n"
        "[DISPLAY]\r\n  FullScreen = false\r\nvsync = false\r\n"
        "[Community]\r\n nickname = Player   \r\nendpoint = https://example.org/api\r\n"
        "[game.futari.display]\r\nfullscreen=false\r\n[game.futari.community]\r\nnickname=Separate\r\n"
        "[game.daioujou.display]\r\nfullscreen=bad\r\n[future]\r\nkey=preserve\r\n";
    Write(config,before);
    SaveSharedPreferences(fixture.root,before,true,"友人-42");
    auto expected=before;
    expected.replace(expected.find("FullScreen = false"),18,"FullScreen = true");
    expected.replace(expected.find("Player"),6,"友人-42");
    Require(Ini::ReadText(config)==expected,"Quick settings changed other text/overrides");
    const auto ini=Ini::Load(config);
    const auto shared=ResolveSharedSettings(ini);
    Require(shared.fullscreen && shared.nickname=="友人-42" && !shared.vsync &&
            shared.endpoint=="https://example.org/api","Shared settings read a game's override");
    for(const auto id:{"espgaluda2","ketsui"}) {
        const auto settings=ResolveSettings(ini,id);
        Require(settings.fullscreen && settings.nickname=="友人-42","Shared preference not inherited");
    }
    Require(!ResolveSettings(ini,"futari").fullscreen && ResolveSettings(ini,"futari").nickname=="Separate",
            "Quick settings removed an explicit game override");
    Reject([&]{SaveSharedPreferences(fixture.root,before,false,"Stale");},"Stale form overwrote editor changes");
    Require(Ini::ReadText(config)==expected,"Stale save changed configuration");
    for(const auto& name:std::array<std::string,7>{"",std::string(65,'a')," leading","trailing ","a\tb","a\nb",std::string("x\0y",3)}) {
        Reject([&]{SaveSharedPreferences(fixture.root,expected,false,name);},"Invalid nickname saved");
        Require(Ini::ReadText(config)==expected,"Invalid nickname partially changed fullscreen");
    }
    for(const auto* source:{"","[display]","[community]\nnickname=Old\n; comment\n[future]\nx=1",
                            "[Community]\r\n; comment\r\n[Display]\r\nvsync=true\r\n"}) {
        Write(config,source);SaveSharedPreferences(fixture.root,source,true,"Player");
        const auto result=ResolveSharedSettings(Ini::Load(config));
        Require(result.fullscreen && result.nickname=="Player","Missing settings section/key insertion");
    }
    const std::array injection{IniEdit{"display","fullscreen","true\n[community]\nnickname=Injected"}};
    Reject([&]{EditIni("",injection);},"Multiline INI edit accepted");
    const auto previous = Ini::ReadText(config);
    const auto reader = CreateFileW(config.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(reader != INVALID_HANDLE_VALUE, "Could not hold a temporary reader on the configuration");
    std::jthread releaseReader([reader] {
        std::this_thread::sleep_for(std::chrono::milliseconds(160));
        CloseHandle(reader);
    });
    SaveSharedPreferences(fixture.root,previous,false,"ReaderTest");
    Require(ResolveSharedSettings(Ini::Load(config)).nickname=="ReaderTest",
            "A temporary reader prevented saving player preferences");
    for(const auto& entry:fs::directory_iterator(config.parent_path()))
        Require(!entry.path().filename().native().starts_with(L"config.ini.pending-"),"Quick-settings transaction leaked");
}
void ContentChecks(Fixture& fixture) {
    constexpr auto hash="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    const std::array first{DataFile{"packages/first/asset.bin",3,hash,false},DataFile{"packages/first/Rom/extra.bin",3,hash,false}};
    const std::array second{DataFile{"packages/second/key.bin",3,hash,false}};
    const std::array packages{ContentPackage{"first","First","packages/first","FIRST",1,first},
                              ContentPackage{"second","Second","packages/second","SECOND",1,second}};
    Game game{"fixture","Fixture","xbox360","game-data/fixture","runtime/fake.exe",true,false,{}, {},packages};
    const auto source=fixture.data/"dlc";
    auto inspect=[&](CheckLevel level=CheckLevel::Full) {return InspectContent(game,source,level);};
    Require(inspect()[0].state==DataState::Missing && inspect()[1].state==DataState::Missing,"Missing DLC blocked base policy");
    Write(source/first[0].path);Write(source/first[1].path);
    Require(inspect()[0].state==DataState::Verified && inspect()[1].state==DataState::Missing,"Single package independence");
    Require(inspect(CheckLevel::Quick)[0].state==DataState::Unverified && !inspect(CheckLevel::Quick)[0].hashes_checked,
            "Quick DLC check claimed verified");
    Write(source/second[0].path,"xyz");
    Require(inspect()[0].state==DataState::Verified && inspect()[1].state==DataState::Incomplete,"Corrupt DLC affected valid sibling");
    Write(source/second[0].path);
    Require(inspect()[1].state==DataState::Verified && inspect()[1].hashes_checked==1,"Full DLC hashes");
    fs::remove(source/first[1].path);
    Require(inspect()[0].state==DataState::Incomplete,"Missing DLC payload accepted");
    Write(source/first[1].path);
    Write(source/"Headers/old.header","old metadata, ignored");
    Require(inspect()[0].state==DataState::Verified && inspect()[1].state==DataState::Verified,"Old sidecars affected payload checks");
    Write(source/"packages/second/unexpected.bin");
    Require(inspect()[1].state==DataState::Incomplete && inspect()[0].state==DataState::Verified,"Additional payload exposed");
    fs::remove(source/"packages/second/unexpected.bin");
    Write(source/second[0].path,"short-or-truncated");
    Require(inspect()[1].state==DataState::Incomplete,"Wrong DLC size accepted");
    Write(source/second[0].path);
    Require(Ini::Parse("").ContentDirectory(game)=="game-data/fixture/dlc","Default DLC location");
    Require(Ini::Parse("").ContentDirectory(game,fixture.data)==source,"External data DLC default");
    Require(Ini::Parse("[game.fixture]\ndlc_dir=auto\n").ContentDirectory(game,fixture.data)==source,"Automatic DLC default ignored external data");
    Require(Ini::Parse("[game.fixture]\ndlc_dir=\n").ContentDirectory(game).empty(),"Explicit DLC disable ignored");
    Require(Ini::Parse("[game.fixture]\ndlc_dir=extra\n").ContentDirectory(game)=="extra","Explicit DLC location ignored");
    Require(FindGame("futari").content.size()==2 && FindGame("espgaluda2").content.empty(),"Content metadata crossed games");
    for(const auto& package:FindGame("futari").content)
      for(const auto& file:package.files)Require(ContentRelativePath(package,file).extension()!=L".header","Generated metadata still required from players");
    const auto original_hash=Sha256(source/first[0].path);
    const std::array layouts{"00000002/FIRST","FIRST","extracted-container",""};
    for(size_t index=0;index<layouts.size();++index) {
      const auto separate=fixture.temporary/("layout-"+std::to_string(index));
      for(const auto& file:first)Write(separate/layouts[index]/ContentRelativePath(packages[0],file));
      const auto results=InspectContent(game,separate,CheckLevel::Full);
      Require(results[0].state==DataState::Verified && results[1].state==DataState::Missing,"Extracted DLC layout resolution");
      Require(results[0].directory==fs::canonical(separate/layouts[index]),"Resolved payload directory not reported");
      fs::remove(separate/layouts[index]/ContentRelativePath(packages[0],first[1]));
      Require(InspectContent(game,separate,CheckLevel::Full)[0].state==DataState::Incomplete,"Partial extracted package missed");
    }
    Require(Sha256(source/first[0].path)==original_hash && !fs::exists(source/"prepared"),"Inspection modified inputs");
    const auto nested=fixture.temporary/"nested-dlc";
    for(const auto& file:first)Write(nested/"archive/contents/package"/ContentRelativePath(packages[0],file));
    const auto hint=InspectContent(game,nested,CheckLevel::Full);
    Require(hint[0].state==DataState::Nested && hint[1].state==DataState::Missing,"Nested DLC reported as absent or affected sibling");
    Require(hint[0].directory==nested/"archive/contents/package" && !hint[0].hashes_checked &&
            hint[0].problems.front().find("dlc_dir")!=std::string::npos,"Nested DLC hint accepted unverified input or missed correction");
    Require(InspectContent(game,hint[0].directory,CheckLevel::Full)[0].state==DataState::Verified,"Corrected nested DLC cannot be verified");
}
void InspectionQueueChecks() {
    launcher::InspectionQueue queue(5);
    Require(queue.Take(3)==3 && !queue.Take(2),"Selected first, only one scan at a time");
    Require(queue.Finish()==3 && queue.Take(0)==0,"Sequential scan after selection");
    Require(!queue.Take(2) && !queue.Take(4) && queue.Finish()==0,"Selection interrupted an active scan");
    Require(queue.Take(4)==4 && queue.Finish()==4,"Latest selection must jump ahead");
    Require(queue.Take(4)==1,"Already inspected selection must not be rescanned");
    queue.RefreshOne(1);
    Require(!queue.Finish() && queue.Take(1)==1,"Stale result after data change");
    Require(queue.Finish()==1 && queue.Take(3)==2 && queue.Finish()==2,"Pending order changed");
    Require(!queue.Take(0) && !queue.Active(),"Scan did not drain");
    queue.RefreshAll();
    Require(queue.Take(2)==2,"Refresh did not start on selected game");
    queue.RefreshAll();
    Require(!queue.Finish() && queue.Take(0)==0,"Old refresh overwrote new state");
}
void ProviderChecks() {
    using namespace launcher;
    Fixture fixture;
    const auto& root=fixture.root;
    const auto inherited=Ini::Parse("[collection]\ngame_data_root=other/game-data\n"
        "[game.futari]\ndata_dir=game-data/futari\n[game.sdoj]\ndata_dir=private-disc\n");
    Require(inherited.DataDirectory(FindGame("futari"))=="other/game-data/futari" &&
            inherited.DataDirectory(FindGame("sdoj"))=="private-disc" &&
            inherited.DataDirectory(FindLauncherGame("donpachi"))=="other/game-data/donpachi",
            "Global library should preserve overrides and replace shipped defaults");
    Require(inherited.ContentDirectory(FindGame("futari"))=="other/game-data/futari/dlc","DLC inheritance");
    const auto other=root/"other/external/SDOJ-Recomp/game_data";
    Write(other/"default.xex");
    Require(OtherCollectionData(SdojProvider(),root,inherited)==other,"Separate SDOJ data not detected");
    const auto custom=Ini::Parse("[provider.eandis.sdoj]\ndata_dir=private-recomp\n");
    Require(ProviderDataOverride(SdojProvider(),root,custom)==root/"private-recomp" &&
            custom.DataDirectory(FindGame("sdoj"))=="game-data/sdoj","Provider overwrote EVAC data");
    Require(BundledProviders().size()==6,"Expected six registered projects");
    Require(LauncherCatalogue().size()==Catalogue().size()+3,"Provider duplicated an existing card");
    Require(FindArcadeRecomp("esprade-arcade")->eeprom=="esprade.eeprom" &&
            FindArcadeRecomp("dodonpachi")->settings=="ddonpach.ini" &&
            FindArcadeRecomp("donpachi")->game.executable=="external/DonPachi-Recomp/donpachi.exe",
            "Legacy arcade paths changed");
    const std::string before="[game.sdoj]\r\neandis=true\r\n; keep\r\n[game.futari]\r\ndata_dir=custom\r\n";
    auto native=ReadRegistry(root,Catalogue()).providers;
    Require(ReadSdojRecomp(Ini::Parse(before)) && !NativeChoice(native,Ini::Parse(before),"futari") &&
            SdojProvider().executable=="external/SDOJ-Recomp/DoDonPachi SaiDaiOuJou.exe","Legacy selection changed");
#ifdef _WIN32
    const IniEdit choice{"game.futari",kProviderKey,"test.futari"};
    Require(!NativeChoice(native,Ini::Parse("[game.futari]\nlinux_provider=cerroverb.futari"),"futari"),
            "Windows must ignore the Linux provider");
#else
    const IniEdit choice{"game.futari","linux_provider","cerroverb.futari"};
#endif
    const auto after=EditIni(before,{&choice,1});
    const auto ini=Ini::Parse(after);
#ifndef _WIN32
    const auto* p=NativeChoice(native,ini,"futari");
    Require(p && p->Program("linux-x64")=="external/futari-linux/futari" &&
            ini.DataDirectory(FindGame("futari"))=="custom" && ReadSdojRecomp(ini),"Invalid selection");
    const IniEdit reset{"game.futari","linux_provider","",true};
    Require(EditIni(after,{&reset,1})==before,"Switching rewrote unrelated configuration");
    Write(root/p->Program("linux-x64"));
    Write(fixture.data/"default.xex");
    const auto plan=InspectNative(*p,root,fixture.data);
    const auto target=root/"external/futari-linux/game_root";
    Require(plan.argument=="--game_data_root="+Utf8(fixture.data) && !fs::exists(target),"Inspection changed installation");
    fs::create_directory(target);
    Require(InspectNative(*p,root,fixture.data).argument==plan.argument,"Empty release directory hid EVAC data");
    Write(target/"default.xex","old");
    Require(InspectNative(*p,root,fixture.data).argument.empty(),"Existing game directory would be replaced");
    Require(InspectNative(*p,root,fixture.data,true).argument==plan.argument,"Ignored explicit data override");
    Reject([&]{NativeChoice(native,Ini::Parse("[game.futari]\nlinux_provider=cerroverb.espgaluda2"),"futari");},
           "Cross-edition provider accepted");
#endif
    const auto file=root/"user-data/providers.json";
    std::string manifest=R"({"format":1,"providers":[{"id":"test.futari","title":"futari","edition":"futari",
        "adapter":"native","repository":"example/test","directory":"test-build","data":"game_root",
        "builds":{"linux-x64":"test","windows-x64":"test.exe"}}]})";
    Write(file,manifest);
    const auto local=ReadRegistry(root,Catalogue()).providers;
    Require(NativeChoice(local,ini,"futari")!=nullptr,
            "Local registration unavailable");

#ifdef _WIN32
    const auto* p=NativeChoice(local,ini,"futari");
    Write(root/p->Program(kProviderTarget));
    Write(root/"external/test-build/game_root/default.xex");
    Require(InspectNative(*p,root,fixture.data).program==root/"external/test-build/test.exe","Windows native layout");
    const auto alternate=Ini::Parse("[provider.test.futari]\ndata_dir=alternate\n");
    Write(root/"alternate/default.xex");
    Require(InspectNative(*p,root,fixture.data,false,&alternate).argument.empty(),"Fixed layout must ignore override");
    auto configurable=*p;
    configurable.acceptsDataRoot=true;
    Require(InspectNative(configurable,root,fixture.data,false,&alternate).data==root/"alternate","Independent project path");
    Require(InspectNative(configurable,root,fixture.data,false,&inherited).data==root/"external/test-build/game_root",
            "Auto selection must honor adjacent data");
#endif
    const auto extra=R"({"format":1,"editions":[{"id":"demo-arcade","title":"demo","name":"Demo Arcade",
        "platform":"arcade","marker":"demo.zip","cover":"demo.png"}],"providers":[{"id":"example.demo",
        "title":"demo","edition":"demo-arcade","adapter":"native","repository":"example/demo",
        "directory":"demo","data":"roms","builds":{"linux-x64":"demo","windows-x64":"demo.exe"}}]})";
    Write(file,extra);
    const auto registry=ReadRegistry(root,Catalogue());
    const auto cache=root/"user-data/providers-online.cache";
    const auto remote=std::string(R"({"format":1,"providers":[{"id":"online.futari","title":"futari","edition":"futari",
        "adapter":"native","repository":"example/online","directory":"online-build","data":"game_root",
        "builds":{"linux-x64":"test","windows-x64":"online.exe"}}]})");
    Write(cache,std::string(kCatalogueUrl)+"\n"+remote);
    const auto cached=ReadRegistry(root,Catalogue());
    Require(cached.Find("demo-arcade") && cached.providers.size()==registry.providers.size()+1,"Offline catalogue lost local registrations");
    Write(cache,std::string(kCatalogueUrl)+"\n{");
    Require(ReadRegistry(root,Catalogue()).providers.size()==registry.providers.size(),"Invalid catalogue disabled local projects");
    Reject([&]{ReadRegistry(root,Catalogue(),extra);},"Remote overwrote a local edition");

    const auto removed=ini;
    Reject([&]{NativeChoice(registry.providers,removed,"futari");},"Missing project silently switched saves");
    Require(!NativeChoice(registry.providers,Ini::Parse("[game.futari]\nlinux_provider=evac\n"),"futari"),
            "Failed to restore built-in runtime after removal");
    Require(registry.Find("demo-arcade") && registry.Find("demo-arcade")->cover==root/"user-data/covers/demo.png" &&
            NativeChoice(registry.providers,ini,"demo-arcade",true)->id=="example.demo","New edition not registered");
    for(const auto& [name,replacement]:std::array{
        std::pair{"test-build","../bad"},std::pair{"test.futari","cerroverb.futari"},std::pair{"native","arcade"}}) {
        auto invalid=manifest;
        invalid.replace(invalid.find(name),std::string_view(name).size(),replacement);
        Write(file,invalid);
        Reject([&]{ReadRegistry(root,Catalogue()).providers;},"Invalid registration accepted");
    }
}
}  // namespace
int main(int argc,char** argv) {
  try {
    SaveReadDelayChecks();
    if(argc==2 && std::string_view(argv[1])=="--save-read-delay") {
      std::cout << checks << " save delay checks passed.\n";
      return 0;
    }
    InspectionQueueChecks();
    ProviderChecks();
    const DisplaySelection uhd{false,3840,2400};
    for(auto current:{DisplaySelection{},uhd,DisplaySelection{false,1536,960}}) {
      const auto choices=launcher::GameDisplayChoices(current,false);
      Require(std::ranges::count(choices,uhd)==1 && std::ranges::count(choices,current)==1,
              "4K 16:10 preset or custom resolution missing or duplicated");
    }
    if(argc==2 && std::string_view(argv[1])=="--data-locations") {
      std::cout << checks << " headless checks passed.\n";
      return 0;
    }
    for(const auto value:{"", "-40", "9999999999999999", "1000px"}) {
      const auto text=std::string("[collection]\nlauncher_covers_width=")+value+"\nlauncher_covers_height=700\n";
      Require(!launcher::ReadWindowSize(Ini::Parse(text)),"Invalid remembered width must fall back to automatic sizing");
    }
    const auto remembered=Ini::Parse("[collection]\nlauncher_covers_width=1000\nlauncher_covers_height=700\nlauncher_banner_width=800\nlauncher_banner_height=900\n");
    const auto grid_size=launcher::ReadWindowSize(remembered);
    Require(grid_size && grid_size->width==1000 && grid_size->height==700,"Use the saved grid dimensions");
    Require(!launcher::ReadWindowSize(Ini::Parse("[collection]\nlauncher_banner_width=800\nlauncher_banner_height=900\n")),
            "A saved banner size must fall back to the automatic grid size");
    const auto scaled_window=launcher::RestoreWindowSize({1000,700},3840,2100,144);
    Require(scaled_window.width==1500 && scaled_window.height==1050,"Saved logical size did not scale with monitor DPI");
    const auto small_screen=launcher::RestoreWindowSize({2000,1800},1280,720,144);
    Require(small_screen.width==1280 && small_screen.height==720,"Saved window must fit a smaller monitor");

    NicknameChecks();
    Fixture fixture;
    MigrationChecks();
    using launcher::Language;
    Fixture language_fixture;
    Require(launcher::ReadLanguage(Ini::Parse(""))==Language::English,"Unspecified launcher language must default to English");
    const auto language_config=EnsureConfig(language_fixture.root);
    Require(launcher::ReadLanguage(Ini::Load(language_config))==Language::English,"A fresh launcher configuration must use English");
    for(const auto lang:{Language::Chinese,Language::Japanese,Language::English}) {
      Require(launcher::ParseLanguage(launcher::LanguageCode(lang))==lang,"Language code round trip");
      const std::array changes{IniEdit{"collection","language",launcher::LanguageCode(lang)}};
      const auto before=std::string("; retain comment\n[future]\nvalue=keep\n[community]\nnickname=Player\n");
      Write(language_config,before);
      UpdateConfig(language_fixture.root,before,changes);
      const auto after=Ini::ReadText(language_config);
      Require(launcher::ReadLanguage(Ini::Parse(after))==lang && after.starts_with(before),"Language save/restart or text preservation");
      SaveSharedPreferences(language_fixture.root,after,true,"Friend");
      Require(launcher::ReadLanguage(Ini::Load(language_config))==lang,"Quick settings overwrote language");
      for(const auto& row:launcher::kTranslations)
        Require(launcher::LocalizedText(row,lang) && launcher::FindTranslation(row.key)==&row,
                "Empty or duplicate localized UI string");
    }
    for(const auto value:{"","fr","ZH","zh-CN","ja\nen"})
      Reject([&]{launcher::ParseLanguage(value);},"Invalid UI language accepted");
    for(auto lang:{Language::Chinese,Language::Japanese,Language::English}) {
      Require(std::wstring_view(launcher::Translate(lang,L"missing-key"))==L"Translation unavailable",
              "Unknown translation must not interrupt the launcher");
      Require(std::wstring_view(launcher::Translate(lang,L"missing-key",L"Unsupported on this system"))==L"Unsupported on this system",
              "Missing entries must use the supplied English fallback");
    }
    for(const auto& game:Catalogue())Require(!game.name_japanese.empty() && game.DisplayName()==game.name_japanese,"Missing Japanese display name");
    constexpr std::string_view hash = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    const std::array files{DataFile{"main.bin",3,hash,true}, DataFile{"res/asset.bin",3,hash,false}};
    const std::array<std::string_view,1> runtime{"runtime/fake.exe"};
    Game game{"fixture","Fixture","xbox360","game-data/fixture","runtime/fake.exe",true,false,files,runtime};
    Require(Catalogue().size() == 13 && Catalogue()[0].id == "futari" && Catalogue()[1].id == "espgaluda2" &&
            Catalogue()[2].id == "ketsui" && Catalogue()[3].id == "sdoj" &&
            Catalogue()[4].id == "daioujou" && Catalogue()[5].id == "esprade" &&
            Catalogue()[6].id == "guwange" && Catalogue()[7].id == "feveron" && Catalogue()[8].id == "garegga" &&
            Catalogue()[9].id == "espgaluda" && Catalogue()[10].id == "ibara" &&
            Catalogue()[11].id == "daioujou-ps2" && Catalogue()[12].id == "rtype-final", "Catalogue order");
    Require(!FindGame("feveron").coming_soon && FindGame("feveron").integrated &&
            FindGame("feveron").community_supported && FindGame("feveron").runtime_files.size()==3,
            "Feveron offline runtime is integrated; community acceptance remains separate");
    Require(FindGame("sdoj").community_supported && FindGame("futari").community_supported &&
            FindGame("espgaluda2").community_supported && FindGame("ketsui").community_supported,
            "Integrated titles must advertise their verified community adapters");
    for(const auto dpi:{96u,120u,144u,192u}) {
      const auto scale=float(dpi)/96;
      const auto frame_width=int(34*scale),frame_height=int(40*scale);
      const auto work_height=1080-int(40*scale);
      const auto grid=launcher::InitialCoverWindowSize(1920,work_height,dpi,frame_width,frame_height,
                                                       launcher::LauncherCatalogue().size());
      Require(grid.width<=1728 && grid.height<=work_height*9/10,
              "Cover window exceeds the monitor work-area allowance");
      const auto client_width=float(grid.width-frame_width)/scale;
      Require(launcher::CoverWidth(client_width)>=184,
              "High DPI squeezed covers instead of reducing columns");
      if(dpi<=144)Require(launcher::CoverColumns(client_width)==4,"Ordinary desktop lost its four-column start");
      if(dpi==96)Require(2*launcher::CoverHeight(launcher::CoverWidth(client_width))+launcher::kCoverRowGap<=
                        float(grid.height-frame_height)/scale-launcher::kCoverHeaderHeight-launcher::kFooterHeight,
                        "1080p default clips the second row of cover captions");
    }
    Require(launcher::InitialCoverWindowSize(1920,1040,96,34,40,1).height==594,
            "Single-row cover catalogue has the expected window height");
    Require(launcher::InitialCoverWindowSize(3840,2100,96,34,40,11).height==1276,
            "Large desktops should show all three cover rows");
    Require(launcher::InitialCoverWindowSize(3840,2100,144,51,60,11).height==1914,
            "A complete library that fits the work area should not be clipped at the ordinary height cap");
    Reject([] { FindGame("unknown"); }, "Unknown game accepted");
    Require(FindGame("espgaluda2").files.size() == 155, "G2 complete inventory");
    auto inspect = [&](CheckLevel level = CheckLevel::Full) { return Inspect(game, fixture.root, fixture.data, level); };
    Require(inspect().state == "missing_data", "Empty data state");
    Require(cave::launcher::MissingGameData(inspect()),"Missing game data is dimmed");
    {
      Inspection pending;pending.state="checking";pending.data_state=DataState::Missing;
      Require(!cave::launcher::MissingGameData(pending),"Pending inspection must not flash as missing data");
      for(const auto state:{DataState::Unverified,DataState::Verified,DataState::Incomplete,
                            DataState::Unsupported,DataState::Nested,DataState::Invalid}) {
        Inspection present;present.state="missing_runtime";present.data_state=state;
        Require(!cave::launcher::MissingGameData(present),"Data status is independent of missing runtime and optional content");
      }
    }
    Write(fixture.data / "main.bin");
    Require(Sha256(fixture.data / "main.bin") == hash, "SHA-256 known vector");
    Require(inspect().state == "incomplete_data", "Missing resource state");
    Write(fixture.data / "res/asset.bin");
    Require(inspect().state == "missing_runtime", "Missing runtime state");
    auto runtimeIssues=InspectRuntime(game,fixture.root);
    Require(runtimeIssues.size()==1 && runtimeIssues.front().kind=="missing" && runtimeIssues.front().error!=0,"Missing runtime detail");
    Write(fixture.root / "runtime/fake.exe");
    const auto blockedRuntime=CreateFileW((fixture.root/L"runtime/fake.exe").c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    Require(blockedRuntime!=INVALID_HANDLE_VALUE,"Cannot set authored sharing lock");
    runtimeIssues=InspectRuntime(game,fixture.root);
    const auto browsing=inspect(CheckLevel::Quick);
    const auto launching=inspect(CheckLevel::Full);
    CloseHandle(blockedRuntime);
    Require(browsing.state=="needs_verification" && launching.state=="missing_runtime",
            "Library must avoid opening executable contents, full check must detect the sharing lock");
    Require(runtimeIssues.size()==1 && runtimeIssues.front().kind=="unreadable" && runtimeIssues.front().error==ERROR_SHARING_VIOLATION,"Inaccessible runtime was called missing");
    Require(InspectRuntime(game,fixture.root).empty(),"Restored file remained unavailable");
    Require(inspect(CheckLevel::Quick).state == "needs_verification" && inspect(CheckLevel::Quick).hashes_checked == 0,
            "Quick scan must not claim verified");
    Require(inspect(CheckLevel::Programs).data_state == DataState::Unverified && inspect(CheckLevel::Programs).hashes_checked == 1,
            "Program verification must not claim complete resource hashes");
    auto verified = inspect();
    Require(verified.state == "ready" && verified.hashes_checked == 2, "Full verification");
    const std::array<std::string_view,1> forbidden{"main.binp"};
    game.forbidden_files = forbidden;
    Require(inspect().state == "ready", "Absent companion rejected base data");
    Write(fixture.data / "main.binp", "authored patch fixture");
    for (const auto level : {CheckLevel::Quick, CheckLevel::Programs, CheckLevel::Full}) {
      const auto patched = inspect(level);
      Require(patched.data_state == DataState::Unsupported && patched.state == "unsupported_version" &&
              patched.problems[0] == "unsupported companion: main.binp", "Undeclared companion accepted");
    }
    // Other titles without this manifest restriction retain their own policy.
    game.forbidden_files = {};
    Require(inspect().state == "ready", "Title-local companion restriction leaked");
    Write(fixture.data / "main.bin", "xyz");
    Require(inspect().state == "unsupported_version", "Same-size wrong program accepted");
    Write(fixture.data / "main.bin"); Write(fixture.data / "res/asset.bin", "xyz");
    Require(inspect().state == "incomplete_data", "Corrupt resource accepted");
    Write(fixture.data / "res/asset.bin");
    game.integrated = false;
    Require(inspect().state == "not_integrated" && inspect().data_state == DataState::Verified, "Unintegrated title marked ready");
    game.coming_soon = true;
    Require(inspect().state == "coming_soon", "Future title marked available");
    game.coming_soon = false; game.integrated = true;
    auto paths = Paths(fixture.root, "fixture", fixture.data);
    ValidateOutputs(paths);
    Require(paths.data == fixture.data && Within(paths.logs, fixture.root), "External/Unicode paths");
    Reject([&] { ValidateOutputs(Paths(fixture.root,"fixture",fixture.root)); }, "Data/output overlap accepted");
    Reject([&] { Paths(fixture.root,"fixture",fixture.data,"../unsafe"); }, "Profile traversal accepted");
    Reject([&] { Resolve(fixture.root,L"C:relative"); }, "Drive-relative path accepted");
    Reject([&] { DataChild(fixture.data,"../escape.bin"); }, "Manifest traversal accepted");
    auto alias = paths; alias.logs = paths.profile;
    Reject([&] { ValidateOutputs(alias); }, "Overlapping output roots accepted");
    const auto ini = Ini::Parse("\xef\xbb\xbf[Collection]\nconfig_version=1\n[Game.Fixture]\nDATA_DIR = 外部 游戏数据\n[game.absent]\ndata_dir=\n");
    Require(ini.DataDirectory(game) == FromUtf8("外部 游戏数据"), "Case/BOM/Unicode INI");
    Require(Ini::Parse("").DataDirectory(game) == "game-data/fixture", "Missing config default");
    Reject([] { Ini::Parse("[x]\na=1\nA=2\n"); }, "Duplicate INI key");
    Reject([] { Ini::Parse("[collection]\nconfig_version=99\n"); }, "Future config version accepted");
    Reject([] { Ini::Parse("[bad\n"); }, "Bad INI section");
    Reject([&] { Ini::Parse("[game.fixture]\ndata_dir=\n").DataDirectory(game); }, "Empty selected path accepted");
    Reject([] { Ini::Parse(std::string("[x]\na=") + char(0xff)); }, "Invalid UTF-8 accepted");
    Require(inspect().state == "ready", "Other-game settings affected current title");
    SettingsChecks(fixture);
    PreferenceChecks(fixture);
    DisplaySelectionChecks(fixture);
    ContentChecks(fixture);
    NestedRootChecks(fixture);
    DataVariantChecks(fixture);
    Ps4ProgramChecks(fixture);
    ArrangePlacementChecks(fixture);
    std::cout << checks << " native checks passed; fixture programs were not executed.\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n'; return 1;
  }
}
