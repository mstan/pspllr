#include "checkpoint.hpp"
#include "compiled_dispatcher.hpp"
#include "compiled_program.hpp"
#include "corpus_runner.hpp"
#include "machine_memory.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

extern "C" const PspCompiledProgramManifestV1
    psprecomp_generated_cpu_branch_manifest;
extern "C" std::uint32_t psprecomp_generated_cpu_branch_invoke(
    std::uint32_t implementation_id, PspCompiledRuntime* runtime,
    PspCompiledExitV1* exit, int* generated_result);
extern "C" int psprecomp_generated_cpu_branch_synthetic_bltzal(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_cpu_branch_synthetic_bltzall(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_cpu_branch_synthetic_bgezal(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_cpu_branch_synthetic_bgezall(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);

namespace {

namespace pcorpus = psprecomp::corpus;
namespace pcosim = psprecomp::cosim;
namespace pcpu = psprecomp::cpu;
namespace pdispatch = psprecomp::dispatch;
namespace pmemory = psprecomp::memory;

constexpr std::uint32_t kImplementationId = 301U;
constexpr std::uint32_t kSecondImplementationId = 302U;
constexpr std::uint32_t kThirdImplementationId = 303U;
constexpr std::uint32_t kFourthImplementationId = 304U;
constexpr std::uint32_t kFifthImplementationId = 305U;
constexpr std::uint32_t kSixthImplementationId = 306U;
constexpr std::uint32_t kSeventhImplementationId = 307U;
constexpr std::uint32_t kEighthImplementationId = 308U;
constexpr std::uint32_t kNinthImplementationId = 309U;
constexpr std::uint32_t kTenthImplementationId = 310U;
constexpr std::uint32_t kEleventhImplementationId = 311U;
constexpr std::uint32_t kTwelfthImplementationId = 312U;
constexpr std::uint32_t kThirteenthImplementationId = 313U;
constexpr std::uint32_t kFourteenthImplementationId = 314U;
constexpr std::uint32_t kFifteenthImplementationId = 315U;
constexpr std::uint32_t kSixteenthImplementationId = 316U;
constexpr std::uint32_t kSeventeenthImplementationId = 317U;
constexpr std::uint32_t kEighteenthImplementationId = 318U;
constexpr std::uint32_t kNineteenthImplementationId = 319U;
constexpr std::uint32_t kTwentiethImplementationId = 320U;
constexpr std::uint32_t kTwentyFirstImplementationId = 321U;
constexpr std::uint32_t kTwentySecondImplementationId = 322U;
constexpr std::uint32_t kTwentyThirdImplementationId = 323U;
constexpr std::uint32_t kTwentyFourthImplementationId = 324U;
constexpr std::uint32_t kTwentyFifthImplementationId = 325U;
constexpr std::uint32_t kTwentySixthImplementationId = 326U;
constexpr std::uint32_t kTwentySeventhImplementationId = 327U;
constexpr std::uint32_t kEntry = 0x0880463cU;
constexpr std::uint32_t kJal = 0x08804654U;
constexpr std::uint32_t kDelay = 0x08804658U;
constexpr std::uint32_t kTarget = 0x08804340U;
constexpr std::uint32_t kLink = 0x0880465cU;
constexpr std::uint32_t kSecondEntry = 0x08804340U;
constexpr std::uint32_t kSecondLw = 0x08804358U;
constexpr std::uint32_t kSecondJal = 0x08804364U;
constexpr std::uint32_t kSecondDelay = 0x08804368U;
constexpr std::uint32_t kSecondTarget = 0x08804378U;
constexpr std::uint32_t kSecondLink = 0x0880436cU;
constexpr std::uint32_t kThirdEntry = 0x08804378U;
constexpr std::uint32_t kThirdLui = 0x08804384U;
constexpr std::uint32_t kThirdAddiu = 0x08804388U;
constexpr std::uint32_t kThirdLw = 0x0880438cU;
constexpr std::uint32_t kThirdJal = 0x08804390U;
constexpr std::uint32_t kThirdDelay = 0x08804394U;
constexpr std::uint32_t kThirdTarget = 0x08808028U;
constexpr std::uint32_t kThirdLink = 0x08804398U;
constexpr std::uint32_t kOutputArgument = 0x0881bb20U;
constexpr std::uint32_t kFourthEntry = 0x08804398U;
constexpr std::uint32_t kFourthJr = 0x088043a4U;
constexpr std::uint32_t kFourthDelay = 0x088043a8U;
constexpr std::uint32_t kFourthTarget = 0x0880465cU;
constexpr std::uint32_t kFifthEntry = 0x0880465cU;
constexpr std::uint32_t kFifthJal = 0x0880465cU;
constexpr std::uint32_t kFifthDelay = 0x08804660U;
constexpr std::uint32_t kFifthTarget = 0x088043a8U;
constexpr std::uint32_t kFifthLink = 0x08804664U;
constexpr std::uint32_t kSixthEntry = 0x088043a8U;
constexpr std::uint32_t kSixthLw = 0x088043c0U;
constexpr std::uint32_t kSixthLui = 0x088043c8U;
constexpr std::uint32_t kSixthAddiu = 0x088043ccU;
constexpr std::uint32_t kSixthJalr = 0x088043d0U;
constexpr std::uint32_t kSixthDelay = 0x088043d4U;
constexpr std::uint32_t kSixthTarget = 0x088043e4U;
constexpr std::uint32_t kSixthLink = 0x088043d8U;
constexpr std::uint32_t kSeventhEntry = 0x088043e4U;
constexpr std::uint32_t kSeventhStore = 0x088043ecU;
constexpr std::uint32_t kSeventhLui = 0x088043f0U;
constexpr std::uint32_t kSeventhAddiu = 0x088043f4U;
constexpr std::uint32_t kSeventhLw = 0x088043f8U;
constexpr std::uint32_t kSeventhJal = 0x088043fcU;
constexpr std::uint32_t kSeventhDelay = 0x08804400U;
constexpr std::uint32_t kSeventhTarget = 0x08808028U;
constexpr std::uint32_t kSeventhLink = 0x08804404U;
constexpr std::uint32_t kSecondOutputArgument = 0x0881bb38U;
constexpr std::uint32_t kEighthEntry = 0x08804404U;
constexpr std::uint32_t kEighthLw = 0x08804408U;
constexpr std::uint32_t kEighthMove = 0x0880440cU;
constexpr std::uint32_t kEighthLui = 0x08804410U;
constexpr std::uint32_t kEighthAddiu = 0x08804414U;
constexpr std::uint32_t kEighthJalr = 0x08804418U;
constexpr std::uint32_t kEighthDelay = 0x0880441cU;
constexpr std::uint32_t kEighthTarget = 0x08804428U;
constexpr std::uint32_t kEighthLink = 0x08804420U;
constexpr std::uint32_t kNinthEntry = 0x08804428U;
constexpr std::uint32_t kNinthMove = 0x0880442cU;
constexpr std::uint32_t kNinthStore = 0x08804430U;
constexpr std::uint32_t kNinthLui = 0x08804434U;
constexpr std::uint32_t kNinthAddiu = 0x08804438U;
constexpr std::uint32_t kNinthLw = 0x0880443cU;
constexpr std::uint32_t kNinthJal = 0x08804440U;
constexpr std::uint32_t kNinthDelay = 0x08804444U;
constexpr std::uint32_t kNinthTarget = 0x08808028U;
constexpr std::uint32_t kNinthLink = 0x08804448U;
constexpr std::uint32_t kThirdOutputArgument = 0x0881bb50U;
constexpr std::uint32_t kTenthEntry = 0x08804448U;
constexpr std::uint32_t kTenthLw = 0x0880444cU;
constexpr std::uint32_t kTenthMove = 0x08804450U;
constexpr std::uint32_t kTenthLui = 0x08804454U;
constexpr std::uint32_t kTenthAddiu = 0x08804458U;
constexpr std::uint32_t kTenthJalr = 0x0880445cU;
constexpr std::uint32_t kTenthDelay = 0x08804460U;
constexpr std::uint32_t kTenthTarget = 0x0880446cU;
constexpr std::uint32_t kTenthLink = 0x08804464U;
constexpr std::uint32_t kEleventhEntry = 0x0880446cU;
constexpr std::uint32_t kEleventhMove = 0x08804470U;
constexpr std::uint32_t kEleventhStore = 0x08804474U;
constexpr std::uint32_t kEleventhLui = 0x08804478U;
constexpr std::uint32_t kEleventhAddiu = 0x0880447cU;
constexpr std::uint32_t kEleventhLw = 0x08804480U;
constexpr std::uint32_t kEleventhJal = 0x08804484U;
constexpr std::uint32_t kEleventhDelay = 0x08804488U;
constexpr std::uint32_t kEleventhTarget = 0x08808028U;
constexpr std::uint32_t kEleventhLink = 0x0880448cU;
constexpr std::uint32_t kFourthOutputArgument = 0x0881bb64U;
constexpr std::uint32_t kTwelfthEntry = 0x0880448cU;
constexpr std::uint32_t kTwelfthLw = 0x08804490U;
constexpr std::uint32_t kTwelfthMove = 0x08804494U;
constexpr std::uint32_t kTwelfthLui = 0x08804498U;
constexpr std::uint32_t kTwelfthAddiu = 0x0880449cU;
constexpr std::uint32_t kTwelfthJalr = 0x088044a0U;
constexpr std::uint32_t kTwelfthDelay = 0x088044a4U;
constexpr std::uint32_t kTwelfthTarget = 0x088044b4U;
constexpr std::uint32_t kTwelfthLink = 0x088044a8U;
constexpr std::uint32_t kThirteenthEntry = 0x088044b4U;
constexpr std::uint32_t kThirteenthMove = 0x088044b8U;
constexpr std::uint32_t kThirteenthStore = 0x088044bcU;
constexpr std::uint32_t kThirteenthLui = 0x088044c0U;
constexpr std::uint32_t kThirteenthAddiu = 0x088044c4U;
constexpr std::uint32_t kThirteenthLw = 0x088044c8U;
constexpr std::uint32_t kThirteenthJal = 0x088044ccU;
constexpr std::uint32_t kThirteenthDelay = 0x088044d0U;
constexpr std::uint32_t kThirteenthTarget = 0x08808028U;
constexpr std::uint32_t kThirteenthLink = 0x088044d4U;
constexpr std::uint32_t kFifthOutputArgument = 0x0881bb80U;
constexpr std::uint32_t kFourteenthEntry = 0x088044d4U;
constexpr std::uint32_t kFourteenthLoadFp = 0x088044d8U;
constexpr std::uint32_t kFourteenthRestoreSp = 0x088044dcU;
constexpr std::uint32_t kFourteenthJr = 0x088044e0U;
constexpr std::uint32_t kFourteenthDelay = 0x088044e4U;
constexpr std::uint32_t kFourteenthTarget = 0x08804664U;
constexpr std::uint32_t kFifteenthEntry = 0x08804664U;
constexpr std::uint32_t kFifteenthDelay = 0x08804668U;
constexpr std::uint32_t kFifteenthTarget = 0x088044e4U;
constexpr std::uint32_t kFifteenthLink = 0x0880466cU;
constexpr std::uint32_t kSixteenthEntry = 0x088044e4U;
constexpr std::uint32_t kSixteenthStoreRa = 0x088044e8U;
constexpr std::uint32_t kSixteenthStoreFp = 0x088044ecU;
constexpr std::uint32_t kSixteenthMoveFp = 0x088044f0U;
constexpr std::uint32_t kSixteenthLiV0 = 0x088044f4U;
constexpr std::uint32_t kSixteenthStore = 0x088044f8U;
constexpr std::uint32_t kSixteenthLw = 0x088044fcU;
constexpr std::uint32_t kSixteenthMove = 0x08804500U;
constexpr std::uint32_t kSixteenthLiT0 = 0x08804504U;
constexpr std::uint32_t kSixteenthBltzal = 0x08804508U;
constexpr std::uint32_t kSixteenthDelay = 0x0880450cU;
constexpr std::uint32_t kSixteenthTarget = 0x0880451cU;
constexpr std::uint32_t kSixteenthLink = 0x08804510U;
constexpr std::uint32_t kSeventeenthEntry = 0x0880451cU;
constexpr std::uint32_t kSeventeenthMove = 0x08804520U;
constexpr std::uint32_t kSeventeenthStore = 0x08804524U;
constexpr std::uint32_t kSeventeenthLui = 0x08804528U;
constexpr std::uint32_t kSeventeenthAddiu = 0x0880452cU;
constexpr std::uint32_t kSeventeenthLw = 0x08804530U;
constexpr std::uint32_t kSeventeenthJal = 0x08804534U;
constexpr std::uint32_t kSeventeenthDelay = 0x08804538U;
constexpr std::uint32_t kSeventeenthTarget = 0x08808028U;
constexpr std::uint32_t kSeventeenthLink = 0x0880453cU;
constexpr std::uint32_t kSixthOutputArgument = 0x0881bb9cU;
constexpr std::uint32_t kSyntheticBltzalEntry = 0x08804510U;
constexpr std::uint32_t kSyntheticBltzalDelay = 0x08804514U;
constexpr std::uint32_t kSyntheticBltzalTaken = 0x08804524U;
constexpr std::uint32_t kSyntheticBltzalFallthrough = 0x08804518U;
constexpr std::uint32_t kSyntheticBltzalLink = 0x08804518U;
constexpr std::uint32_t kEighteenthEntry = 0x0880453cU;
constexpr std::uint32_t kEighteenthLw = 0x08804540U;
constexpr std::uint32_t kEighteenthMove = 0x08804544U;
constexpr std::uint32_t kEighteenthLiT0 = 0x08804548U;
constexpr std::uint32_t kEighteenthBltzall = 0x0880454cU;
constexpr std::uint32_t kEighteenthDelay = 0x08804550U;
constexpr std::uint32_t kEighteenthTarget = 0x08804560U;
constexpr std::uint32_t kEighteenthLink = 0x08804554U;
constexpr std::uint32_t kNineteenthEntry = 0x08804560U;
constexpr std::uint32_t kNineteenthMove = 0x08804564U;
constexpr std::uint32_t kNineteenthStore = 0x08804568U;
constexpr std::uint32_t kNineteenthLui = 0x0880456cU;
constexpr std::uint32_t kNineteenthAddiu = 0x08804570U;
constexpr std::uint32_t kNineteenthLw = 0x08804574U;
constexpr std::uint32_t kNineteenthJal = 0x08804578U;
constexpr std::uint32_t kNineteenthDelay = 0x0880457cU;
constexpr std::uint32_t kNineteenthTarget = 0x08808028U;
constexpr std::uint32_t kNineteenthLink = 0x08804580U;
constexpr std::uint32_t kSeventhOutputArgument = 0x0881bbb4U;
constexpr std::uint32_t kSyntheticBltzallEntry = 0x08804554U;
constexpr std::uint32_t kSyntheticBltzallDelay = 0x08804558U;
constexpr std::uint32_t kSyntheticBltzallTaken = 0x08804568U;
constexpr std::uint32_t kSyntheticBltzallFallthrough = 0x0880455cU;
constexpr std::uint32_t kSyntheticBltzallLink = 0x0880455cU;
constexpr std::uint32_t kTwentiethEntry = 0x08804580U;
constexpr std::uint32_t kTwentiethLoadFp = 0x08804584U;
constexpr std::uint32_t kTwentiethRestoreSp = 0x08804588U;
constexpr std::uint32_t kTwentiethJr = 0x0880458cU;
constexpr std::uint32_t kTwentiethDelay = 0x08804590U;
constexpr std::uint32_t kTwentiethTarget = 0x0880466cU;
constexpr std::uint32_t kTwentiethEnd = 0x08804594U;
constexpr std::uint32_t kTwentyFirstEntry = 0x0880466cU;
constexpr std::uint32_t kTwentyFirstDelay = 0x08804670U;
constexpr std::uint32_t kTwentyFirstTarget = 0x08804590U;
constexpr std::uint32_t kTwentyFirstLink = 0x08804674U;
constexpr std::uint32_t kTwentySecondEntry = 0x08804590U;
constexpr std::uint32_t kTwentySecondStoreRa = 0x08804594U;
constexpr std::uint32_t kTwentySecondStoreFp = 0x08804598U;
constexpr std::uint32_t kTwentySecondMoveFp = 0x0880459cU;
constexpr std::uint32_t kTwentySecondLiV0 = 0x088045a0U;
constexpr std::uint32_t kTwentySecondStore = 0x088045a4U;
constexpr std::uint32_t kTwentySecondLw = 0x088045a8U;
constexpr std::uint32_t kTwentySecondMove = 0x088045acU;
constexpr std::uint32_t kTwentySecondLiT0 = 0x088045b0U;
constexpr std::uint32_t kTwentySecondBgezal = 0x088045b4U;
constexpr std::uint32_t kTwentySecondDelay = 0x088045b8U;
constexpr std::uint32_t kTwentySecondTarget = 0x088045c8U;
constexpr std::uint32_t kTwentySecondLink = 0x088045bcU;
constexpr std::uint32_t kTwentyThirdEntry = 0x088045c8U;
constexpr std::uint32_t kTwentyThirdMove = 0x088045ccU;
constexpr std::uint32_t kTwentyThirdStore = 0x088045d0U;
constexpr std::uint32_t kTwentyThirdLui = 0x088045d4U;
constexpr std::uint32_t kTwentyThirdAddiu = 0x088045d8U;
constexpr std::uint32_t kTwentyThirdLw = 0x088045dcU;
constexpr std::uint32_t kTwentyThirdJal = 0x088045e0U;
constexpr std::uint32_t kTwentyThirdDelay = 0x088045e4U;
constexpr std::uint32_t kTwentyThirdTarget = 0x08808028U;
constexpr std::uint32_t kTwentyThirdLink = 0x088045e8U;
constexpr std::uint32_t kEighthOutputArgument = 0x0881bbd0U;
constexpr std::uint32_t kTwentyFourthEntry = 0x088045e8U;
constexpr std::uint32_t kTwentyFourthStore = 0x088045e8U;
constexpr std::uint32_t kTwentyFourthLw = 0x088045ecU;
constexpr std::uint32_t kTwentyFourthMove = 0x088045f0U;
constexpr std::uint32_t kTwentyFourthLiT0 = 0x088045f4U;
constexpr std::uint32_t kTwentyFourthBgezall = 0x088045f8U;
constexpr std::uint32_t kTwentyFourthDelay = 0x088045fcU;
constexpr std::uint32_t kTwentyFourthTarget = 0x0880460cU;
constexpr std::uint32_t kTwentyFourthLink = 0x08804600U;
constexpr std::uint32_t kTwentyFifthEntry = 0x0880460cU;
constexpr std::uint32_t kTwentyFifthMove = 0x08804610U;
constexpr std::uint32_t kTwentyFifthStore = 0x08804614U;
constexpr std::uint32_t kTwentyFifthLui = 0x08804618U;
constexpr std::uint32_t kTwentyFifthAddiu = 0x0880461cU;
constexpr std::uint32_t kTwentyFifthLw = 0x08804620U;
constexpr std::uint32_t kTwentyFifthJal = 0x08804624U;
constexpr std::uint32_t kTwentyFifthDelay = 0x08804628U;
constexpr std::uint32_t kTwentyFifthTarget = 0x08808028U;
constexpr std::uint32_t kTwentyFifthLink = 0x0880462cU;
constexpr std::uint32_t kNinthOutputArgument = 0x0881bbe8U;
constexpr std::uint32_t kTwentySixthEntry = 0x0880462cU;
constexpr std::uint32_t kTwentySixthLoadRa = 0x0880462cU;
constexpr std::uint32_t kTwentySixthLoadFp = 0x08804630U;
constexpr std::uint32_t kTwentySixthRestoreSp = 0x08804634U;
constexpr std::uint32_t kTwentySixthJr = 0x08804638U;
constexpr std::uint32_t kTwentySixthDelay = 0x0880463cU;
constexpr std::uint32_t kTwentySixthTarget = 0x08804674U;
constexpr std::uint32_t kTwentySeventhEntry = 0x08804674U;
constexpr std::uint32_t kTwentySeventhMoveV0 = 0x08804674U;
constexpr std::uint32_t kTwentySeventhMoveSp = 0x08804678U;
constexpr std::uint32_t kTwentySeventhLoadRa = 0x0880467cU;
constexpr std::uint32_t kTwentySeventhLoadFp = 0x08804680U;
constexpr std::uint32_t kTwentySeventhRestoreSp = 0x08804684U;
constexpr std::uint32_t kTwentySeventhJr = 0x08804688U;
constexpr std::uint32_t kTwentySeventhDelay = 0x0880468cU;
constexpr std::uint32_t kSyntheticBgezalEntry = 0x088045bcU;
constexpr std::uint32_t kSyntheticBgezalDelay = 0x088045c0U;
constexpr std::uint32_t kSyntheticBgezalTaken = 0x088045d0U;
constexpr std::uint32_t kSyntheticBgezalFallthrough = 0x088045c4U;
constexpr std::uint32_t kSyntheticBgezalLink = 0x088045c4U;
constexpr std::uint32_t kSyntheticBgezallEntry = 0x08804600U;
constexpr std::uint32_t kSyntheticBgezallDelay = 0x08804604U;
constexpr std::uint32_t kSyntheticBgezallTaken = 0x08804614U;
constexpr std::uint32_t kSyntheticBgezallFallthrough = 0x08804608U;
constexpr std::uint32_t kSyntheticBgezallLink = 0x08804608U;
constexpr std::uint32_t kInitialStack = 0x09fff000U;
constexpr std::uint32_t kStack = kInitialStack - 16U;
constexpr std::uint32_t kSecondStack = kStack - 16U;
constexpr std::uint32_t kThirdStack = kSecondStack - 16U;
constexpr std::uint32_t kFourthStack = kThirdStack - 16U;
constexpr std::uint32_t kFifthStack = kFourthStack - 16U;
constexpr std::uint32_t kSentinel = 0x0badf00cU;
constexpr std::array<std::uint32_t, 4> kInitialStackWords{{
    0U, 0U, 0U, kSentinel,
}};
constexpr char kArtifactId[] =
    "pspautotests/cpu/cpu_alu/cpu_branch.prx";
constexpr char kRelocatedDigest[] =
    "sha256:relocated-image-v1:"
    "2ab344c71bc201ac6f1df7855c16cecc60030f9396160fc42e38374e7109fc35";

void require(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

class GeneratedAdapter final : public pdispatch::CompiledProgramAdapter {
 public:
  const PspCompiledProgramManifestV1* manifest() const noexcept override {
    return &psprecomp_generated_cpu_branch_manifest;
  }

  pdispatch::CompiledInvocationResult invoke(
      const pdispatch::CompiledImplementationId implementation_id,
      PspCompiledRuntime& runtime,
      PspCompiledExitV1& output) noexcept override {
    int generated_result = 0;
    const auto status = psprecomp_generated_cpu_branch_invoke(
        implementation_id, &runtime, &output, &generated_result);
    return {static_cast<PspCompiledInvokeStatus>(status), generated_result};
  }
};

struct PreparedPair final {
  PreparedPair()
      : interpreted(
            pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX)),
        compiled(
            pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX)),
        registry(pdispatch::import_compiled_program_manifest(
            psprecomp_generated_cpu_branch_manifest)),
        dispatcher(registry, adapter) {
    require(interpreted.ready(),
            "interpreter cpu_branch preparation failed: " +
                interpreted.detail);
    require(compiled.ready(),
            "compiled cpu_branch preparation failed: " + compiled.detail);
  }

  pcorpus::PreparedCpuBranchFirstBlock interpreted;
  pcorpus::PreparedCpuBranchFirstBlock compiled;
  pdispatch::CompiledBlockRegistry registry;
  GeneratedAdapter adapter;
  pdispatch::SingleMainCompiledDispatcher dispatcher;
  pcpu::CooperativeScheduler interpreted_scheduler;
  pcpu::CooperativeScheduler compiled_scheduler;
};

struct PairSummary final {
  pcpu::RunSummary interpreted;
  pdispatch::CompiledDispatchSummary compiled;
};

PairSummary run_pair(PreparedPair& pair, const std::size_t budget) {
  const pcpu::Interpreter interpreter;
  const pcpu::InstructionTiming timing;
  PairSummary result;
  result.interpreted = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, interpreter, budget, timing);
  result.compiled = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      interpreter, pair.compiled_scheduler, budget, timing);
  require(result.interpreted.reason == pcpu::StopReason::InstructionBudget &&
              result.interpreted.instructions == budget &&
              result.compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled.instructions == budget &&
              result.compiled.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              result.compiled.implementation_id ==
                  (budget <= 8U ? kImplementationId
                   : budget <= 19U ? kSecondImplementationId
                                   : kThirdImplementationId) &&
              result.interpreted.cycle == result.compiled.cycle,
          "cpu_branch engines did not stop at the exact requested frontier");

  pcosim::Protocol protocol;
  require(protocol.submit(
                       pcosim::Engine::Interpreter,
                       pcosim::make_checkpoint(
                           0U, result.interpreted.cycle,
                           pair.interpreted.main,
                           pair.interpreted.media_engine,
                           *pair.interpreted.memory))
              .waiting(),
          "cpu_branch interpreter checkpoint was not admitted first");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, result.compiled.cycle, pair.compiled.main,
                              pair.compiled.media_engine,
                              *pair.compiled.memory));
  require(comparison.equal() && !protocol.failed(),
          "compiled cpu_branch block diverged at " + comparison.field);
  return result;
}

PairSummary run_pair_after_first_output(PreparedPair& pair,
                                        const std::size_t budget) {
  auto* interpreted_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
  auto* compiled_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.compiled);
  require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
          "return-block setup did not expose the first output boundary");
  const auto interpreted_prefix = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, 28U,
      pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
  const auto compiled_prefix = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, 28U,
      pcpu::InstructionTiming{}, nullptr, compiled_boundary);
  require(interpreted_prefix.reason == pcpu::StopReason::InstructionBoundary &&
              interpreted_prefix.instructions == 27U &&
              compiled_prefix.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBoundary &&
              compiled_prefix.instructions == 27U,
          "return-block setup did not stop at the first output");
  const auto interpreted_output =
      pcorpus::service_cpu_branch_first_output(pair.interpreted);
  const auto compiled_output =
      pcorpus::service_cpu_branch_first_output(pair.compiled);
  require(interpreted_output.serviced() && compiled_output.serviced() &&
              interpreted_output.transcript == compiled_output.transcript,
          "return-block setup could not service the first output");

  PairSummary result;
  result.interpreted = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, budget,
      pcpu::InstructionTiming{});
  result.compiled = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, budget,
      pcpu::InstructionTiming{});
  require(result.interpreted.reason == pcpu::StopReason::InstructionBudget &&
              result.interpreted.instructions == budget &&
              result.compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled.instructions == budget &&
              result.compiled.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              result.compiled.implementation_id ==
                  (budget <= 5U ? kFourthImplementationId
                   : budget <= 7U ? kFifthImplementationId
                   : budget <= 19U ? kSixthImplementationId
                                   : kSeventhImplementationId),
          "return block did not stop at its exact compiled frontier");
  pcosim::Protocol protocol;
  require(protocol
              .submit(pcosim::Engine::Interpreter,
                      pcosim::make_checkpoint(
                          0U, 27U + budget, pair.interpreted.main,
                          pair.interpreted.media_engine,
                          *pair.interpreted.memory))
              .waiting(),
          "return-block interpreter checkpoint was not admitted");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 27U + budget, pair.compiled.main,
                              pair.compiled.media_engine,
                              *pair.compiled.memory));
  require(comparison.equal(),
          "compiled return block diverged at " + comparison.field);
  return result;
}

PairSummary run_pair_after_second_output(PreparedPair& pair,
                                         const std::size_t budget,
                                         const bool install_final_boundary =
                                             false) {
  auto* interpreted_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
  auto* compiled_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.compiled);
  require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
          "third-output setup did not expose its sealed boundary");
  const auto interpreted_first = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, 28U,
      pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
  const auto compiled_first = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, 28U,
      pcpu::InstructionTiming{}, nullptr, compiled_boundary);
  const auto interpreted_first_output =
      pcorpus::service_cpu_branch_first_output(pair.interpreted);
  const auto compiled_first_output =
      pcorpus::service_cpu_branch_first_output(pair.compiled);
  require(interpreted_first.reason ==
                  pcpu::StopReason::InstructionBoundary &&
              interpreted_first.instructions == 27U &&
              compiled_first.reason ==
                  pdispatch::CompiledDispatchStopReason::
                      InstructionBoundary &&
              compiled_first.instructions == 27U &&
              interpreted_first_output.serviced() &&
              compiled_first_output.serviced(),
          "third-output setup could not service the first output");

  const auto interpreted_second = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, 28U,
      pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
  const auto compiled_second = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, 28U,
      pcpu::InstructionTiming{}, nullptr, compiled_boundary);
  const auto interpreted_second_output =
      pcorpus::service_cpu_branch_second_output(pair.interpreted);
  const auto compiled_second_output =
      pcorpus::service_cpu_branch_second_output(pair.compiled);
  require(interpreted_second.reason ==
                  pcpu::StopReason::InstructionBoundary &&
              interpreted_second.instructions == 27U &&
              compiled_second.reason ==
                  pdispatch::CompiledDispatchStopReason::
                      InstructionBoundary &&
              compiled_second.instructions == 27U &&
              interpreted_second_output.serviced() &&
              compiled_second_output.serviced() &&
              interpreted_second_output.transcript ==
                  compiled_second_output.transcript,
          "third-output setup could not service the second output");

  PairSummary result;
  result.interpreted = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? interpreted_boundary : nullptr);
  result.compiled = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? compiled_boundary : nullptr);
  require(result.interpreted.reason == pcpu::StopReason::InstructionBudget &&
              result.interpreted.instructions == budget &&
              result.compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled.instructions == budget &&
              result.compiled.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              result.compiled.implementation_id ==
                  (budget <= 7U ? kEighthImplementationId
                                : kNinthImplementationId),
          "post-second-output route missed its exact compiled frontier");
  pcosim::Protocol protocol;
  require(protocol
              .submit(pcosim::Engine::Interpreter,
                      pcosim::make_checkpoint(
                          0U, 54U + budget, pair.interpreted.main,
                          pair.interpreted.media_engine,
                          *pair.interpreted.memory))
              .waiting(),
          "post-second-output interpreter checkpoint was not admitted");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 54U + budget, pair.compiled.main,
                              pair.compiled.media_engine,
                              *pair.compiled.memory));
  require(comparison.equal(),
          "compiled third-output route diverged at " + comparison.field);
  return result;
}

PairSummary run_pair_after_third_output(
    PreparedPair& pair, const std::size_t budget,
    const bool install_final_boundary = false) {
  auto* interpreted_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
  auto* compiled_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.compiled);
  require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
          "fourth-output setup did not expose its sealed boundary");

  const auto observe_and_service =
      [&](const std::size_t observation_budget,
          const std::size_t expected_instructions,
          const std::uint64_t expected_cycle,
          const auto service, const char* const detail) {
        const auto interpreted_observed = pair.interpreted_scheduler.run(
            pair.interpreted.main, pair.interpreted.media_engine,
            *pair.interpreted.memory, pcpu::Interpreter{},
            observation_budget, pcpu::InstructionTiming{}, nullptr,
            interpreted_boundary);
        const auto compiled_observed = pair.dispatcher.run(
            pair.compiled.main, pair.compiled.media_engine,
            *pair.compiled.memory, pcpu::Interpreter{},
            pair.compiled_scheduler, observation_budget,
            pcpu::InstructionTiming{}, nullptr, compiled_boundary);
        const auto interpreted_output = service(pair.interpreted);
        const auto compiled_output = service(pair.compiled);
        require(interpreted_observed.reason ==
                        pcpu::StopReason::InstructionBoundary &&
                    interpreted_observed.instructions ==
                        expected_instructions &&
                    interpreted_observed.cycle == expected_cycle &&
                    compiled_observed.reason ==
                        pdispatch::CompiledDispatchStopReason::
                            InstructionBoundary &&
                    compiled_observed.instructions ==
                        expected_instructions &&
                    compiled_observed.cycle == expected_cycle &&
                    interpreted_output.serviced() &&
                    compiled_output.serviced() &&
                    interpreted_output.transcript ==
                        compiled_output.transcript,
                detail);
      };
  observe_and_service(
      28U, 27U, 27U, pcorpus::service_cpu_branch_first_output,
      "fourth-output setup could not service the first output");
  observe_and_service(
      28U, 27U, 54U, pcorpus::service_cpu_branch_second_output,
      "fourth-output setup could not service the second output");
  observe_and_service(
      16U, 15U, 69U, pcorpus::service_cpu_branch_third_output,
      "fourth-output setup could not service the third output");

  PairSummary result;
  result.interpreted = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? interpreted_boundary : nullptr);
  result.compiled = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? compiled_boundary : nullptr);
  require(result.interpreted.reason == pcpu::StopReason::InstructionBudget &&
              result.interpreted.instructions == budget &&
              result.compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled.instructions == budget &&
              result.compiled.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              result.compiled.implementation_id ==
                  (budget <= 7U ? kTenthImplementationId
                                : kEleventhImplementationId),
          "post-third-output route missed its exact compiled frontier");
  pcosim::Protocol protocol;
  require(protocol
              .submit(pcosim::Engine::Interpreter,
                      pcosim::make_checkpoint(
                          0U, 69U + budget, pair.interpreted.main,
                          pair.interpreted.media_engine,
                          *pair.interpreted.memory))
              .waiting(),
          "post-third-output interpreter checkpoint was not admitted");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 69U + budget, pair.compiled.main,
                              pair.compiled.media_engine,
                              *pair.compiled.memory));
  require(comparison.equal(),
          "compiled fourth-output route diverged at " + comparison.field);
  return result;
}

PairSummary run_pair_after_fourth_output(
    PreparedPair& pair, const std::size_t budget,
    const bool install_final_boundary = false) {
  auto* interpreted_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
  auto* compiled_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.compiled);
  require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
          "fifth-output setup did not expose its sealed boundary");

  const auto observe_and_service =
      [&](const std::size_t observation_budget,
          const std::size_t expected_instructions,
          const std::uint64_t expected_cycle,
          const auto service, const char* const detail) {
        const auto interpreted_observed = pair.interpreted_scheduler.run(
            pair.interpreted.main, pair.interpreted.media_engine,
            *pair.interpreted.memory, pcpu::Interpreter{},
            observation_budget, pcpu::InstructionTiming{}, nullptr,
            interpreted_boundary);
        const auto compiled_observed = pair.dispatcher.run(
            pair.compiled.main, pair.compiled.media_engine,
            *pair.compiled.memory, pcpu::Interpreter{},
            pair.compiled_scheduler, observation_budget,
            pcpu::InstructionTiming{}, nullptr, compiled_boundary);
        const auto interpreted_output = service(pair.interpreted);
        const auto compiled_output = service(pair.compiled);
        require(interpreted_observed.reason ==
                        pcpu::StopReason::InstructionBoundary &&
                    interpreted_observed.instructions ==
                        expected_instructions &&
                    interpreted_observed.cycle == expected_cycle &&
                    compiled_observed.reason ==
                        pdispatch::CompiledDispatchStopReason::
                            InstructionBoundary &&
                    compiled_observed.instructions ==
                        expected_instructions &&
                    compiled_observed.cycle == expected_cycle &&
                    interpreted_output.serviced() &&
                    compiled_output.serviced() &&
                    interpreted_output.transcript ==
                        compiled_output.transcript,
                detail);
      };
  observe_and_service(
      28U, 27U, 27U, pcorpus::service_cpu_branch_first_output,
      "fifth-output setup could not service the first output");
  observe_and_service(
      28U, 27U, 54U, pcorpus::service_cpu_branch_second_output,
      "fifth-output setup could not service the second output");
  observe_and_service(
      16U, 15U, 69U, pcorpus::service_cpu_branch_third_output,
      "fifth-output setup could not service the third output");
  observe_and_service(
      16U, 15U, 84U, pcorpus::service_cpu_branch_fourth_output,
      "fifth-output setup could not service the fourth output");

  PairSummary result;
  result.interpreted = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? interpreted_boundary : nullptr);
  result.compiled = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? compiled_boundary : nullptr);
  require(result.interpreted.reason == pcpu::StopReason::InstructionBudget &&
              result.interpreted.instructions == budget &&
              result.compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled.instructions == budget &&
              result.compiled.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              result.compiled.implementation_id ==
                  (budget <= 7U ? kTwelfthImplementationId
                                : kThirteenthImplementationId),
          "post-fourth-output route missed its exact compiled frontier");
  pcosim::Protocol protocol;
  require(protocol
              .submit(pcosim::Engine::Interpreter,
                      pcosim::make_checkpoint(
                          0U, 84U + budget, pair.interpreted.main,
                          pair.interpreted.media_engine,
                          *pair.interpreted.memory))
              .waiting(),
          "post-fourth-output interpreter checkpoint was not admitted");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 84U + budget, pair.compiled.main,
                              pair.compiled.media_engine,
                              *pair.compiled.memory));
  require(comparison.equal(),
          "compiled fifth-output route diverged at " + comparison.field);
  return result;
}

PairSummary run_pair_after_fifth_output(
    PreparedPair& pair, const std::size_t budget,
    const bool install_final_boundary = false) {
  auto* interpreted_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
  auto* compiled_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.compiled);
  require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
          "sixth-output setup did not expose its sealed boundary");

  const auto observe_and_service =
      [&](const std::size_t observation_budget,
          const std::size_t expected_instructions,
          const std::uint64_t expected_cycle,
          const auto service, const char* const detail) {
        const auto interpreted_observed = pair.interpreted_scheduler.run(
            pair.interpreted.main, pair.interpreted.media_engine,
            *pair.interpreted.memory, pcpu::Interpreter{},
            observation_budget, pcpu::InstructionTiming{}, nullptr,
            interpreted_boundary);
        const auto compiled_observed = pair.dispatcher.run(
            pair.compiled.main, pair.compiled.media_engine,
            *pair.compiled.memory, pcpu::Interpreter{},
            pair.compiled_scheduler, observation_budget,
            pcpu::InstructionTiming{}, nullptr, compiled_boundary);
        const auto interpreted_output = service(pair.interpreted);
        const auto compiled_output = service(pair.compiled);
        require(interpreted_observed.reason ==
                        pcpu::StopReason::InstructionBoundary &&
                    interpreted_observed.instructions ==
                        expected_instructions &&
                    interpreted_observed.cycle == expected_cycle &&
                    compiled_observed.reason ==
                        pdispatch::CompiledDispatchStopReason::
                            InstructionBoundary &&
                    compiled_observed.instructions ==
                        expected_instructions &&
                    compiled_observed.cycle == expected_cycle &&
                    interpreted_output.serviced() &&
                    compiled_output.serviced() &&
                    interpreted_output.transcript ==
                        compiled_output.transcript,
                detail);
      };
  observe_and_service(
      28U, 27U, 27U, pcorpus::service_cpu_branch_first_output,
      "sixth-output setup could not service the first output");
  observe_and_service(
      28U, 27U, 54U, pcorpus::service_cpu_branch_second_output,
      "sixth-output setup could not service the second output");
  observe_and_service(
      16U, 15U, 69U, pcorpus::service_cpu_branch_third_output,
      "sixth-output setup could not service the third output");
  observe_and_service(
      16U, 15U, 84U, pcorpus::service_cpu_branch_fourth_output,
      "sixth-output setup could not service the fourth output");
  observe_and_service(
      16U, 15U, 99U, pcorpus::service_cpu_branch_fifth_output,
      "sixth-output setup could not service the fifth output");

  PairSummary result;
  result.interpreted = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? interpreted_boundary : nullptr);
  result.compiled = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? compiled_boundary : nullptr);
  const auto expected_implementation =
      budget <= 5U
          ? kFourteenthImplementationId
          : budget <= 7U
                ? kFifteenthImplementationId
                : budget <= 18U ? kSixteenthImplementationId
                                : kSeventeenthImplementationId;
  require(result.interpreted.reason == pcpu::StopReason::InstructionBudget &&
              result.interpreted.instructions == budget &&
              result.compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled.instructions == budget &&
              result.compiled.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              result.compiled.implementation_id == expected_implementation,
          "post-fifth-output route missed its exact compiled frontier");
  pcosim::Protocol protocol;
  require(protocol
              .submit(pcosim::Engine::Interpreter,
                      pcosim::make_checkpoint(
                          0U, 99U + budget, pair.interpreted.main,
                          pair.interpreted.media_engine,
                          *pair.interpreted.memory))
              .waiting(),
          "post-fifth-output interpreter checkpoint was not admitted");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 99U + budget, pair.compiled.main,
                              pair.compiled.media_engine,
                              *pair.compiled.memory));
  require(comparison.equal(),
          "compiled sixth-output route diverged at " + comparison.field);
  return result;
}

PairSummary run_pair_after_sixth_output(
    PreparedPair& pair, const std::size_t budget,
    const bool install_final_boundary = false) {
  auto* interpreted_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
  auto* compiled_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.compiled);
  require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
          "seventh-output setup did not expose its sealed boundary");

  const auto observe_and_service =
      [&](const std::size_t observation_budget,
          const std::size_t expected_instructions,
          const std::uint64_t expected_cycle,
          const auto service, const char* const detail) {
        const auto interpreted_observed = pair.interpreted_scheduler.run(
            pair.interpreted.main, pair.interpreted.media_engine,
            *pair.interpreted.memory, pcpu::Interpreter{},
            observation_budget, pcpu::InstructionTiming{}, nullptr,
            interpreted_boundary);
        const auto compiled_observed = pair.dispatcher.run(
            pair.compiled.main, pair.compiled.media_engine,
            *pair.compiled.memory, pcpu::Interpreter{},
            pair.compiled_scheduler, observation_budget,
            pcpu::InstructionTiming{}, nullptr, compiled_boundary);
        const auto interpreted_output = service(pair.interpreted);
        const auto compiled_output = service(pair.compiled);
        require(interpreted_observed.reason ==
                        pcpu::StopReason::InstructionBoundary &&
                    interpreted_observed.instructions ==
                        expected_instructions &&
                    interpreted_observed.cycle == expected_cycle &&
                    compiled_observed.reason ==
                        pdispatch::CompiledDispatchStopReason::
                            InstructionBoundary &&
                    compiled_observed.instructions ==
                        expected_instructions &&
                    compiled_observed.cycle == expected_cycle &&
                    interpreted_output.serviced() &&
                    compiled_output.serviced() &&
                    interpreted_output.transcript ==
                        compiled_output.transcript,
                detail);
      };
  observe_and_service(
      28U, 27U, 27U, pcorpus::service_cpu_branch_first_output,
      "seventh-output setup could not service the first output");
  observe_and_service(
      28U, 27U, 54U, pcorpus::service_cpu_branch_second_output,
      "seventh-output setup could not service the second output");
  observe_and_service(
      16U, 15U, 69U, pcorpus::service_cpu_branch_third_output,
      "seventh-output setup could not service the third output");
  observe_and_service(
      16U, 15U, 84U, pcorpus::service_cpu_branch_fourth_output,
      "seventh-output setup could not service the fourth output");
  observe_and_service(
      16U, 15U, 99U, pcorpus::service_cpu_branch_fifth_output,
      "seventh-output setup could not service the fifth output");
  observe_and_service(
      27U, 26U, 125U, pcorpus::service_cpu_branch_sixth_output,
      "seventh-output setup could not service the sixth output");

  PairSummary result;
  result.interpreted = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? interpreted_boundary : nullptr);
  result.compiled = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? compiled_boundary : nullptr);
  require(result.interpreted.reason == pcpu::StopReason::InstructionBudget &&
              result.interpreted.instructions == budget &&
              result.compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled.instructions == budget &&
              result.compiled.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              result.compiled.implementation_id ==
                  (budget <= 6U ? kEighteenthImplementationId
                                : kNineteenthImplementationId),
          "post-sixth-output route missed its exact compiled frontier");
  pcosim::Protocol protocol;
  require(protocol
              .submit(pcosim::Engine::Interpreter,
                      pcosim::make_checkpoint(
                          0U, 125U + budget, pair.interpreted.main,
                          pair.interpreted.media_engine,
                          *pair.interpreted.memory))
              .waiting(),
          "post-sixth-output interpreter checkpoint was not admitted");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 125U + budget, pair.compiled.main,
                              pair.compiled.media_engine,
                              *pair.compiled.memory));
  require(comparison.equal(),
          "compiled seventh-output route diverged at " + comparison.field);
  return result;
}

PairSummary run_pair_after_seventh_output(
    PreparedPair& pair, const std::size_t budget,
    const bool install_final_boundary = false) {
  auto* interpreted_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
  auto* compiled_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.compiled);
  require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
          "eighth-output setup did not expose its sealed boundary");

  const auto landed = run_pair_after_sixth_output(pair, 14U, true);
  require(landed.interpreted.instructions == 14U &&
              landed.compiled.instructions == 14U &&
              pair.compiled.main.pc == kNineteenthTarget &&
              pair.compiled.main.retired_cycles == 139U,
          "eighth-output setup did not land at output seven");
  const auto interpreted_observed = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
      pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
  const auto compiled_observed = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine,
      *pair.compiled.memory, pcpu::Interpreter{},
      pair.compiled_scheduler, 1U, pcpu::InstructionTiming{}, nullptr,
      compiled_boundary);
  const auto interpreted_output =
      pcorpus::service_cpu_branch_seventh_output(pair.interpreted);
  const auto compiled_output =
      pcorpus::service_cpu_branch_seventh_output(pair.compiled);
  require(interpreted_observed.reason ==
                  pcpu::StopReason::InstructionBoundary &&
              interpreted_observed.instructions == 0U &&
              compiled_observed.reason ==
                  pdispatch::CompiledDispatchStopReason::
                      InstructionBoundary &&
              compiled_observed.instructions == 0U &&
              interpreted_output.serviced() && compiled_output.serviced() &&
              interpreted_output.transcript == compiled_output.transcript,
          "eighth-output setup could not service the seventh output");

  PairSummary result;
  result.interpreted = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? interpreted_boundary : nullptr);
  result.compiled = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? compiled_boundary : nullptr);
  const auto expected_implementation =
      budget <= 5U
          ? kTwentiethImplementationId
          : budget <= 7U
                ? kTwentyFirstImplementationId
                : budget <= 18U ? kTwentySecondImplementationId
                                : kTwentyThirdImplementationId;
  require(result.interpreted.reason == pcpu::StopReason::InstructionBudget &&
              result.interpreted.instructions == budget &&
              result.compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled.instructions == budget &&
              result.compiled.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              result.compiled.implementation_id == expected_implementation,
          "post-seventh-output route missed its exact compiled frontier");
  pcosim::Protocol protocol;
  require(protocol
              .submit(pcosim::Engine::Interpreter,
                      pcosim::make_checkpoint(
                          0U, 139U + budget, pair.interpreted.main,
                          pair.interpreted.media_engine,
                          *pair.interpreted.memory))
              .waiting(),
          "post-seventh-output interpreter checkpoint was not admitted");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 139U + budget, pair.compiled.main,
                              pair.compiled.media_engine,
                              *pair.compiled.memory));
  require(comparison.equal(),
          "compiled eighth-output route diverged at " + comparison.field);
  return result;
}

void land_after_eighth_output(PreparedPair& pair) {
  auto* interpreted_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
  auto* compiled_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.compiled);
  require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
          "ninth-output setup did not expose its sealed boundary");
  const auto landed = run_pair_after_seventh_output(pair, 26U, true);
  require(landed.interpreted.instructions == 26U &&
              landed.compiled.instructions == 26U &&
              pair.interpreted.main.pc == kTwentyThirdTarget &&
              pair.compiled.main.pc == kTwentyThirdTarget &&
              pair.compiled.main.retired_cycles == 165U,
          "ninth-output setup did not land at output eight");
  const auto interpreted_observed = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
      pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
  const auto compiled_observed = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine,
      *pair.compiled.memory, pcpu::Interpreter{},
      pair.compiled_scheduler, 1U, pcpu::InstructionTiming{}, nullptr,
      compiled_boundary);
  const auto interpreted_output =
      pcorpus::service_cpu_branch_eighth_output(pair.interpreted);
  const auto compiled_output =
      pcorpus::service_cpu_branch_eighth_output(pair.compiled);
  require(interpreted_observed.reason ==
                  pcpu::StopReason::InstructionBoundary &&
              interpreted_observed.instructions == 0U &&
              compiled_observed.reason ==
                  pdispatch::CompiledDispatchStopReason::
                      InstructionBoundary &&
              compiled_observed.instructions == 0U &&
              interpreted_output.serviced() && compiled_output.serviced() &&
              interpreted_output.transcript == compiled_output.transcript,
          "ninth-output setup could not service the eighth output");
}

PairSummary run_pair_from_eighth_output(PreparedPair& pair,
                                        const std::size_t budget,
                                        const bool install_final_boundary =
                                            false) {
  auto* interpreted_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
  auto* compiled_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.compiled);
  require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
          "post-eighth-output route lost its sealed boundary");
  PairSummary result;
  result.interpreted = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? interpreted_boundary : nullptr);
  result.compiled = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, budget,
      pcpu::InstructionTiming{}, nullptr,
      install_final_boundary ? compiled_boundary : nullptr);
  const auto expected_implementation =
      budget <= 6U
          ? kTwentyFourthImplementationId
          : budget <= 14U
                ? kTwentyFifthImplementationId
                : budget <= 19U ? kTwentySixthImplementationId
                                : kTwentySeventhImplementationId;
  require(result.interpreted.reason == pcpu::StopReason::InstructionBudget &&
              result.interpreted.instructions == budget &&
              result.compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled.instructions == budget &&
              result.compiled.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              result.compiled.implementation_id == expected_implementation,
          "post-eighth-output route missed its exact compiled frontier");
  pcosim::Protocol protocol;
  require(protocol
              .submit(pcosim::Engine::Interpreter,
                      pcosim::make_checkpoint(
                          0U, 165U + budget, pair.interpreted.main,
                          pair.interpreted.media_engine,
                          *pair.interpreted.memory))
              .waiting(),
          "post-eighth-output interpreter checkpoint was not admitted");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 165U + budget, pair.compiled.main,
                              pair.compiled.media_engine,
                              *pair.compiled.memory));
  require(comparison.equal(),
          "compiled final route diverged at " + comparison.field);
  return result;
}

PairSummary run_pair_after_eighth_output(
    PreparedPair& pair, const std::size_t budget,
    const bool install_final_boundary = false) {
  land_after_eighth_output(pair);
  return run_pair_from_eighth_output(pair, budget, install_final_boundary);
}

void land_after_ninth_output(PreparedPair& pair) {
  land_after_eighth_output(pair);
  auto* interpreted_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
  auto* compiled_boundary =
      pcorpus::cpu_branch_first_output_boundary(pair.compiled);
  require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
          "final-return setup did not expose its sealed boundary");
  const auto landed = run_pair_from_eighth_output(pair, 14U, true);
  require(landed.interpreted.instructions == 14U &&
              landed.compiled.instructions == 14U &&
              pair.interpreted.main.pc == kTwentyFifthTarget &&
              pair.compiled.main.pc == kTwentyFifthTarget &&
              pair.compiled.main.retired_cycles == 179U,
          "final-return setup did not land at output nine");
  const auto interpreted_observed = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
      pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
  const auto compiled_observed = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine,
      *pair.compiled.memory, pcpu::Interpreter{}, pair.compiled_scheduler, 1U,
      pcpu::InstructionTiming{}, nullptr, compiled_boundary);
  const auto interpreted_output =
      pcorpus::service_cpu_branch_ninth_output(pair.interpreted);
  const auto compiled_output =
      pcorpus::service_cpu_branch_ninth_output(pair.compiled);
  require(interpreted_observed.reason ==
                  pcpu::StopReason::InstructionBoundary &&
              interpreted_observed.instructions == 0U &&
              compiled_observed.reason ==
                  pdispatch::CompiledDispatchStopReason::
                      InstructionBoundary &&
              compiled_observed.instructions == 0U &&
              interpreted_output.serviced() && compiled_output.serviced() &&
              interpreted_output.transcript == compiled_output.transcript &&
              compiled_output.transcript ==
                  "bgezall: ra order: 00000002\n",
          "final-return setup could not service the ninth output");
}

PairSummary run_pair_from_ninth_output(PreparedPair& pair,
                                       const std::size_t budget) {
  PairSummary result;
  result.interpreted = pair.interpreted_scheduler.run(
      pair.interpreted.main, pair.interpreted.media_engine,
      *pair.interpreted.memory, pcpu::Interpreter{}, budget,
      pcpu::InstructionTiming{});
  result.compiled = pair.dispatcher.run(
      pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
      pcpu::Interpreter{}, pair.compiled_scheduler, budget,
      pcpu::InstructionTiming{});
  require(result.interpreted.reason == pcpu::StopReason::InstructionBudget &&
              result.interpreted.instructions == budget &&
              result.compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              result.compiled.instructions == budget &&
              result.compiled.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              result.compiled.implementation_id ==
                  (budget <= 5U ? kTwentySixthImplementationId
                                : kTwentySeventhImplementationId),
          "post-ninth-output route missed its exact compiled frontier");
  pcosim::Protocol protocol;
  require(protocol
              .submit(pcosim::Engine::Interpreter,
                      pcosim::make_checkpoint(
                          0U, 179U + budget, pair.interpreted.main,
                          pair.interpreted.media_engine,
                          *pair.interpreted.memory))
              .waiting(),
          "post-ninth-output interpreter checkpoint was not admitted");
  const auto comparison = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 179U + budget, pair.compiled.main,
                              pair.compiled.media_engine,
                              *pair.compiled.memory));
  require(comparison.equal(),
          "compiled final-return route diverged at " + comparison.field);
  return result;
}

void require_second_block_stack_state(
    pcorpus::PreparedCpuBranchFirstBlock& prepared,
    const std::uint32_t first_word = 0xffffffffU) {
  const std::array<std::uint32_t, 4> expected{{
      first_word, 0U, kStack, kLink,
  }};
  pcpu::MemoryFault fault;
  for (std::size_t index = 0U; index < expected.size(); ++index) {
    const auto address =
        kSecondStack + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t backing = 1U;
    std::uint32_t cached = 1U;
    require(prepared.memory->device_read(address, 4U, backing, fault) &&
                backing == 0U,
            "cpu_branch second block leaked a dirty stack store to backing");
    require(prepared.memory->cpu_read(prepared.main,
                                      pmemory::CpuReadKind::Data, address, 4U,
                                      cached, fault) &&
                cached == expected[index],
            "cpu_branch second block produced the wrong D-cache stack word");
  }
}

void require_third_block_stack_state(
    pcorpus::PreparedCpuBranchFirstBlock& prepared,
    const std::uint32_t first_word = 0xffffffffU) {
  const std::array<std::uint32_t, 4> expected{{
      first_word, 0U, kStack, kFifthLink,
  }};
  pcpu::MemoryFault fault;
  for (std::size_t index = 0U; index < expected.size(); ++index) {
    const auto address =
        kThirdStack + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t backing = 1U;
    std::uint32_t cached = 1U;
    require(prepared.memory->device_read(address, 4U, backing, fault) &&
                backing == 0U &&
                prepared.memory->cpu_read(
                    prepared.main, pmemory::CpuReadKind::Data, address, 4U,
                    cached, fault) &&
                cached == expected[index],
            "test_jalr frame lost cached/backing isolation");
  }
}

void require_fourth_block_stack_state(
    pcorpus::PreparedCpuBranchFirstBlock& prepared,
    const std::uint32_t first_word = 0xffffffffU) {
  const std::array<std::uint32_t, 4> expected{{
      first_word, 0U, kStack, kFifteenthLink,
  }};
  pcpu::MemoryFault fault;
  for (std::size_t index = 0U; index < expected.size(); ++index) {
    const auto address =
        kFourthStack + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t backing = 1U;
    std::uint32_t cached = 1U;
    require(prepared.memory->device_read(address, 4U, backing, fault) &&
                backing == 0U &&
                prepared.memory->cpu_read(
                    prepared.main, pmemory::CpuReadKind::Data, address, 4U,
                    cached, fault) &&
                cached == expected[index],
            "test_bltzal frame lost cached/backing isolation");
  }
}

void require_fifth_block_stack_state(
    pcorpus::PreparedCpuBranchFirstBlock& prepared,
    const std::uint32_t first_word = 0xffffffffU) {
  const std::array<std::uint32_t, 4> expected{{
      first_word, 0U, kStack, kTwentyFirstLink,
  }};
  pcpu::MemoryFault fault;
  for (std::size_t index = 0U; index < expected.size(); ++index) {
    const auto address =
        kFifthStack + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t backing = 1U;
    std::uint32_t cached = 1U;
    require(prepared.memory->device_read(address, 4U, backing, fault) &&
                backing == 0U &&
                prepared.memory->cpu_read(
                    prepared.main, pmemory::CpuReadKind::Data, address, 4U,
                    cached, fault) &&
                cached == expected[index],
            "test_bgezal frame lost cached/backing isolation");
  }
}

void require_stack_state(
    pcorpus::PreparedCpuBranchFirstBlock& prepared,
    const std::array<std::uint32_t, 4>& expected = kInitialStackWords) {
  pcpu::MemoryFault fault;
  for (std::size_t index = 0U; index < expected.size(); ++index) {
    const auto address = kStack + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t backing = 1U;
    std::uint32_t cached = 1U;
    require(prepared.memory->device_read(address, 4U, backing, fault) &&
                backing == 0U,
            "cpu_branch prologue leaked a dirty stack store to backing");
    require(prepared.memory->cpu_read(prepared.main,
                                      pmemory::CpuReadKind::Data, address, 4U,
                                      cached, fault) &&
                cached == expected[index],
            "cpu_branch prologue produced the wrong D-cache stack word");
  }
}

void manifest_is_exact_hash_pinned_data() {
  const auto& manifest = psprecomp_generated_cpu_branch_manifest;
  require(manifest.abi_version == PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION &&
              manifest.struct_size == sizeof(PspCompiledProgramManifestV1) &&
              manifest.artifact_count == 1U && manifest.artifacts != nullptr,
          "generated cpu_branch manifest header changed");
  const auto& artifact = manifest.artifacts[0];
  require(std::string(artifact.artifact_id) == kArtifactId &&
              artifact.profile == PSPRECOMP_COMPILED_PROFILE_MAIN &&
              artifact.span_count == 10U && artifact.spans != nullptr &&
              artifact.spans[0].begin == kSecondEntry &&
              artifact.spans[0].end == kSecondLink &&
              artifact.spans[1].begin == kThirdEntry &&
              artifact.spans[1].end == kSixthLink &&
              artifact.spans[2].begin == kSeventhEntry &&
              artifact.spans[2].end == kEighthLink &&
              artifact.spans[3].begin == kNinthEntry &&
              artifact.spans[3].end == kTenthLink &&
              artifact.spans[4].begin == kEleventhEntry &&
              artifact.spans[4].end == kTwelfthLink &&
              artifact.spans[5].begin == kThirteenthEntry &&
              artifact.spans[5].end == kSixteenthLink &&
              artifact.spans[6].begin == kSeventeenthEntry &&
              artifact.spans[6].end == kEighteenthLink &&
              artifact.spans[7].begin == kNineteenthEntry &&
              artifact.spans[7].end == kTwentySecondLink &&
              artifact.spans[8].begin == kTwentyThirdEntry &&
              artifact.spans[8].end == kTwentyFourthLink &&
              artifact.spans[9].begin == kTwentyFifthEntry &&
              artifact.spans[9].end == kTwentySeventhDelay + 4U &&
              artifact.entry_count == 27U &&
              artifact.entries != nullptr &&
              artifact.entries[0].implementation_id == kImplementationId &&
              artifact.entries[0].block != nullptr,
          "generated cpu_branch artifact routing changed");
  const auto& block = *artifact.entries[0].block;
  require(block.entry_pc == kEntry && block.entry_next_pc == kEntry + 4U &&
              block.entry_in_delay_slot == 0U &&
              block.entry_delay_slot_owner_pc == 0U &&
              block.profile == PSPRECOMP_COMPILED_PROFILE_MAIN &&
              block.instruction_visibility_epoch == 1U &&
              std::string(block.module) == kArtifactId &&
              std::string(block.segment) == ".text" &&
              std::string(block.edge) == "hash-pinned test-main" &&
              std::string(block.post_relocation_digest) == kRelocatedDigest &&
              std::string(block.last_executable_writer) ==
                  "PrxImage+MemoryAdapter",
          "generated cpu_branch block lost exact prepared identity");
  const auto& second_entry = artifact.entries[1];
  require(second_entry.implementation_id == kSecondImplementationId &&
              second_entry.block != nullptr,
          "generated cpu_branch test_jal entry routing changed");
  const auto& second_block = *second_entry.block;
  require(second_block.entry_pc == kSecondEntry &&
              second_block.entry_next_pc == kSecondEntry + 4U &&
              second_block.entry_in_delay_slot == 0U &&
              second_block.entry_delay_slot_owner_pc == 0U &&
              second_block.profile == PSPRECOMP_COMPILED_PROFILE_MAIN &&
              second_block.instruction_visibility_epoch == 1U &&
              std::string(second_block.module) == kArtifactId &&
              std::string(second_block.segment) == ".text" &&
              std::string(second_block.edge) == "hash-pinned test-main" &&
              std::string(second_block.post_relocation_digest) ==
                  kRelocatedDigest &&
              std::string(second_block.last_executable_writer) ==
                  "PrxImage+MemoryAdapter",
          "generated cpu_branch second block lost exact prepared identity");
  const auto& third_entry = artifact.entries[2];
  require(third_entry.implementation_id == kThirdImplementationId &&
              third_entry.block != nullptr,
          "generated cpu_branch output-call entry routing changed");
  const auto& third_block = *third_entry.block;
  require(third_block.entry_pc == kThirdEntry &&
              third_block.entry_next_pc == kThirdEntry + 4U &&
              third_block.entry_in_delay_slot == 0U &&
              third_block.entry_delay_slot_owner_pc == 0U &&
              third_block.profile == PSPRECOMP_COMPILED_PROFILE_MAIN &&
              third_block.instruction_visibility_epoch == 1U &&
              std::string(third_block.module) == kArtifactId &&
              std::string(third_block.segment) == ".text" &&
              std::string(third_block.edge) == "hash-pinned test-main" &&
              std::string(third_block.post_relocation_digest) ==
                  kRelocatedDigest &&
              std::string(third_block.last_executable_writer) ==
                  "PrxImage+MemoryAdapter",
          "generated cpu_branch third block lost exact prepared identity");
  const auto& fourth_entry = artifact.entries[3];
  require(fourth_entry.implementation_id == kFourthImplementationId &&
              fourth_entry.block != nullptr,
          "generated cpu_branch return entry routing changed");
  const auto& fourth_block = *fourth_entry.block;
  require(fourth_block.entry_pc == kFourthEntry &&
              fourth_block.entry_next_pc == kFourthEntry + 4U &&
              fourth_block.entry_in_delay_slot == 0U &&
              fourth_block.entry_delay_slot_owner_pc == 0U &&
              fourth_block.profile == PSPRECOMP_COMPILED_PROFILE_MAIN &&
              fourth_block.instruction_visibility_epoch == 1U &&
              std::string(fourth_block.module) == kArtifactId &&
              std::string(fourth_block.segment) == ".text" &&
              std::string(fourth_block.edge) == "hash-pinned test-main" &&
              std::string(fourth_block.post_relocation_digest) ==
                  kRelocatedDigest &&
              std::string(fourth_block.last_executable_writer) ==
                  "PrxImage+MemoryAdapter",
          "generated cpu_branch return block lost exact prepared identity");
  const auto& fifth_entry = artifact.entries[4];
  require(fifth_entry.implementation_id == kFifthImplementationId &&
              fifth_entry.block != nullptr &&
              fifth_entry.block->entry_pc == kFifthEntry,
          "generated cpu_branch test_jalr caller routing changed");
  const auto& sixth_entry = artifact.entries[5];
  require(sixth_entry.implementation_id == kSixthImplementationId &&
              sixth_entry.block != nullptr &&
              sixth_entry.block->entry_pc == kSixthEntry &&
              sixth_entry.block->entry_next_pc == kSixthEntry + 4U &&
              sixth_entry.block->entry_in_delay_slot == 0U &&
              sixth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(sixth_entry.block->module) == kArtifactId &&
              std::string(sixth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch test_jalr entry routing changed");
  const auto& seventh_entry = artifact.entries[6];
  require(seventh_entry.implementation_id == kSeventhImplementationId &&
              seventh_entry.block != nullptr &&
              seventh_entry.block->entry_pc == kSeventhEntry &&
              seventh_entry.block->entry_next_pc == kSeventhEntry + 4U &&
              seventh_entry.block->entry_in_delay_slot == 0U &&
              seventh_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(seventh_entry.block->module) == kArtifactId &&
              std::string(seventh_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch second-output-call routing changed");
  const auto& eighth_entry = artifact.entries[7];
  require(eighth_entry.implementation_id == kEighthImplementationId &&
              eighth_entry.block != nullptr &&
              eighth_entry.block->entry_pc == kEighthEntry &&
              eighth_entry.block->entry_next_pc == kEighthEntry + 4U &&
              eighth_entry.block->entry_in_delay_slot == 0U &&
              eighth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(eighth_entry.block->module) == kArtifactId &&
              std::string(eighth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch non-ra JALR routing changed");
  const auto& ninth_entry = artifact.entries[8];
  require(ninth_entry.implementation_id == kNinthImplementationId &&
              ninth_entry.block != nullptr &&
              ninth_entry.block->entry_pc == kNinthEntry &&
              ninth_entry.block->entry_next_pc == kNinthEntry + 4U &&
              ninth_entry.block->entry_in_delay_slot == 0U &&
              ninth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(ninth_entry.block->module) == kArtifactId &&
              std::string(ninth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch third-output-call routing changed");
  const auto& tenth_entry = artifact.entries[9];
  require(tenth_entry.implementation_id == kTenthImplementationId &&
              tenth_entry.block != nullptr &&
              tenth_entry.block->entry_pc == kTenthEntry &&
              tenth_entry.block->entry_next_pc == kTenthEntry + 4U &&
              tenth_entry.block->entry_in_delay_slot == 0U &&
              tenth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(tenth_entry.block->module) == kArtifactId &&
              std::string(tenth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch ordered non-ra JALR routing changed");
  const auto& eleventh_entry = artifact.entries[10];
  require(eleventh_entry.implementation_id == kEleventhImplementationId &&
              eleventh_entry.block != nullptr &&
              eleventh_entry.block->entry_pc == kEleventhEntry &&
              eleventh_entry.block->entry_next_pc == kEleventhEntry + 4U &&
              eleventh_entry.block->entry_in_delay_slot == 0U &&
              eleventh_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(eleventh_entry.block->module) == kArtifactId &&
              std::string(eleventh_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch fourth-output-call routing changed");
  const auto& twelfth_entry = artifact.entries[11];
  require(twelfth_entry.implementation_id == kTwelfthImplementationId &&
              twelfth_entry.block != nullptr &&
              twelfth_entry.block->entry_pc == kTwelfthEntry &&
              twelfth_entry.block->entry_next_pc == kTwelfthEntry + 4U &&
              twelfth_entry.block->entry_in_delay_slot == 0U &&
              twelfth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(twelfth_entry.block->module) == kArtifactId &&
              std::string(twelfth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch rs/rd-alias JALR routing changed");
  const auto& thirteenth_entry = artifact.entries[12];
  require(thirteenth_entry.implementation_id ==
                  kThirteenthImplementationId &&
              thirteenth_entry.block != nullptr &&
              thirteenth_entry.block->entry_pc == kThirteenthEntry &&
              thirteenth_entry.block->entry_next_pc ==
                  kThirteenthEntry + 4U &&
              thirteenth_entry.block->entry_in_delay_slot == 0U &&
              thirteenth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(thirteenth_entry.block->module) == kArtifactId &&
              std::string(thirteenth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch fifth-output-call routing changed");
  const auto& fourteenth_entry = artifact.entries[13];
  require(fourteenth_entry.implementation_id ==
                  kFourteenthImplementationId &&
              fourteenth_entry.block != nullptr &&
              fourteenth_entry.block->entry_pc == kFourteenthEntry &&
              fourteenth_entry.block->entry_next_pc ==
                  kFourteenthEntry + 4U &&
              fourteenth_entry.block->entry_in_delay_slot == 0U &&
              fourteenth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(fourteenth_entry.block->module) == kArtifactId &&
              std::string(
                  fourteenth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch BLTZAL return routing changed");
  const auto& fifteenth_entry = artifact.entries[14];
  require(fifteenth_entry.implementation_id ==
                  kFifteenthImplementationId &&
              fifteenth_entry.block != nullptr &&
              fifteenth_entry.block->entry_pc == kFifteenthEntry &&
              fifteenth_entry.block->entry_next_pc ==
                  kFifteenthEntry + 4U &&
              fifteenth_entry.block->entry_in_delay_slot == 0U &&
              fifteenth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(fifteenth_entry.block->module) == kArtifactId &&
              std::string(fifteenth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch BLTZAL caller routing changed");
  const auto& sixteenth_entry = artifact.entries[15];
  require(sixteenth_entry.implementation_id ==
                  kSixteenthImplementationId &&
              sixteenth_entry.block != nullptr &&
              sixteenth_entry.block->entry_pc == kSixteenthEntry &&
              sixteenth_entry.block->entry_next_pc ==
                  kSixteenthEntry + 4U &&
              sixteenth_entry.block->entry_in_delay_slot == 0U &&
              sixteenth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(sixteenth_entry.block->module) == kArtifactId &&
              std::string(sixteenth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch BLTZAL entry routing changed");
  const auto& seventeenth_entry = artifact.entries[16];
  require(seventeenth_entry.implementation_id ==
                  kSeventeenthImplementationId &&
              seventeenth_entry.block != nullptr &&
              seventeenth_entry.block->entry_pc == kSeventeenthEntry &&
              seventeenth_entry.block->entry_next_pc ==
                  kSeventeenthEntry + 4U &&
              seventeenth_entry.block->entry_in_delay_slot == 0U &&
              seventeenth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(seventeenth_entry.block->module) == kArtifactId &&
              std::string(
                  seventeenth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch sixth-output-call routing changed");
  const auto& eighteenth_entry = artifact.entries[17];
  require(eighteenth_entry.implementation_id ==
                  kEighteenthImplementationId &&
              eighteenth_entry.block != nullptr &&
              eighteenth_entry.block->entry_pc == kEighteenthEntry &&
              eighteenth_entry.block->entry_next_pc ==
                  kEighteenthEntry + 4U &&
              eighteenth_entry.block->entry_in_delay_slot == 0U &&
              eighteenth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(eighteenth_entry.block->module) == kArtifactId &&
              std::string(
                  eighteenth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch BLTZALL-entry routing changed");
  const auto& nineteenth_entry = artifact.entries[18];
  require(nineteenth_entry.implementation_id ==
                  kNineteenthImplementationId &&
              nineteenth_entry.block != nullptr &&
              nineteenth_entry.block->entry_pc == kNineteenthEntry &&
              nineteenth_entry.block->entry_next_pc ==
                  kNineteenthEntry + 4U &&
              nineteenth_entry.block->entry_in_delay_slot == 0U &&
              nineteenth_entry.block->entry_delay_slot_owner_pc == 0U &&
              std::string(nineteenth_entry.block->module) == kArtifactId &&
              std::string(
                  nineteenth_entry.block->post_relocation_digest) ==
                  kRelocatedDigest,
          "generated cpu_branch seventh-output-call routing changed");
  const auto& twentieth_entry = artifact.entries[19];
  require(twentieth_entry.implementation_id ==
                  kTwentiethImplementationId &&
              twentieth_entry.block != nullptr &&
              twentieth_entry.block->entry_pc == kTwentiethEntry &&
              twentieth_entry.block->entry_next_pc ==
                  kTwentiethEntry + 4U &&
              twentieth_entry.block->entry_in_delay_slot == 0U &&
              twentieth_entry.block->entry_delay_slot_owner_pc == 0U,
          "generated cpu_branch BGEZAL-return routing changed");
  const auto& twenty_first_entry = artifact.entries[20];
  require(twenty_first_entry.implementation_id ==
                  kTwentyFirstImplementationId &&
              twenty_first_entry.block != nullptr &&
              twenty_first_entry.block->entry_pc == kTwentyFirstEntry &&
              twenty_first_entry.block->entry_next_pc ==
                  kTwentyFirstEntry + 4U &&
              twenty_first_entry.block->entry_in_delay_slot == 0U &&
              twenty_first_entry.block->entry_delay_slot_owner_pc == 0U,
          "generated cpu_branch BGEZAL-caller routing changed");
  const auto& twenty_second_entry = artifact.entries[21];
  require(twenty_second_entry.implementation_id ==
                  kTwentySecondImplementationId &&
              twenty_second_entry.block != nullptr &&
              twenty_second_entry.block->entry_pc ==
                  kTwentySecondEntry &&
              twenty_second_entry.block->entry_next_pc ==
                  kTwentySecondEntry + 4U &&
              twenty_second_entry.block->entry_in_delay_slot == 0U &&
              twenty_second_entry.block->entry_delay_slot_owner_pc == 0U,
          "generated cpu_branch BGEZAL-entry routing changed");
  const auto& twenty_third_entry = artifact.entries[22];
  require(twenty_third_entry.implementation_id ==
                  kTwentyThirdImplementationId &&
              twenty_third_entry.block != nullptr &&
              twenty_third_entry.block->entry_pc == kTwentyThirdEntry &&
              twenty_third_entry.block->entry_next_pc ==
                  kTwentyThirdEntry + 4U &&
              twenty_third_entry.block->entry_in_delay_slot == 0U &&
              twenty_third_entry.block->entry_delay_slot_owner_pc == 0U,
          "generated cpu_branch eighth-output-call routing changed");
  const auto& twenty_fourth_entry = artifact.entries[23];
  require(twenty_fourth_entry.implementation_id ==
                  kTwentyFourthImplementationId &&
              twenty_fourth_entry.block != nullptr &&
              twenty_fourth_entry.block->entry_pc == kTwentyFourthEntry &&
              twenty_fourth_entry.block->entry_next_pc ==
                  kTwentyFourthEntry + 4U &&
              twenty_fourth_entry.block->entry_in_delay_slot == 0U &&
              twenty_fourth_entry.block->entry_delay_slot_owner_pc == 0U,
          "generated cpu_branch BGEZALL-entry routing changed");
  const auto& twenty_fifth_entry = artifact.entries[24];
  require(twenty_fifth_entry.implementation_id ==
                  kTwentyFifthImplementationId &&
              twenty_fifth_entry.block != nullptr &&
              twenty_fifth_entry.block->entry_pc == kTwentyFifthEntry &&
              twenty_fifth_entry.block->entry_next_pc ==
                  kTwentyFifthEntry + 4U &&
              twenty_fifth_entry.block->entry_in_delay_slot == 0U &&
              twenty_fifth_entry.block->entry_delay_slot_owner_pc == 0U,
          "generated cpu_branch ninth-output-call routing changed");
  const auto& twenty_sixth_entry = artifact.entries[25];
  require(twenty_sixth_entry.implementation_id ==
                  kTwentySixthImplementationId &&
              twenty_sixth_entry.block != nullptr &&
              twenty_sixth_entry.block->entry_pc == kTwentySixthEntry &&
              twenty_sixth_entry.block->entry_next_pc ==
                  kTwentySixthEntry + 4U &&
              twenty_sixth_entry.block->entry_in_delay_slot == 0U &&
              twenty_sixth_entry.block->entry_delay_slot_owner_pc == 0U,
          "generated cpu_branch BGEZALL-return routing changed");
  const auto& twenty_seventh_entry = artifact.entries[26];
  require(twenty_seventh_entry.implementation_id ==
                  kTwentySeventhImplementationId &&
              twenty_seventh_entry.block != nullptr &&
              twenty_seventh_entry.block->entry_pc == kTwentySeventhEntry &&
              twenty_seventh_entry.block->entry_next_pc ==
                  kTwentySeventhEntry + 4U &&
              twenty_seventh_entry.block->entry_in_delay_slot == 0U &&
              twenty_seventh_entry.block->entry_delay_slot_owner_pc == 0U,
          "generated cpu_branch main-return routing changed");
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    const pdispatch::CompiledBlockRegistry hole_registry(
        pdispatch::import_compiled_program_manifest(
            psprecomp_generated_cpu_branch_manifest));
    for (const auto hole :
         {kEighthLink, kEighthLink + 4U, kTenthLink, kTenthLink + 4U,
          kTwelfthLink, kTwelfthLink + 4U, kTwelfthLink + 8U,
          kSixteenthLink, kSixteenthLink + 4U,
          kSixteenthLink + 8U, kEighteenthLink,
          kEighteenthLink + 4U, kEighteenthLink + 8U,
          kTwentySecondLink, kTwentySecondLink + 4U,
          kTwentySecondLink + 8U, kTwentyFourthLink,
          kTwentyFourthLink + 4U, kTwentyFourthLink + 8U}) {
      prepared.main.pc = hole;
      prepared.main.next_pc = hole + 4U;
      prepared.main.in_delay_slot = false;
      prepared.main.delay_slot_owner_pc = 0U;
      require(hole_registry.select(prepared.main).status ==
                  pdispatch::CompiledSelectionStatus::NoEntry,
              "skipped non-ra link path acquired a compiled route");
    }
  }

  PspCompiledExitV1 untouched{};
  untouched.reason = PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION;
  int generated_result = 71;
  require(psprecomp_generated_cpu_branch_invoke(
              999U, nullptr, &untouched, &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID &&
              generated_result == 71 &&
              untouched.reason == PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
          "unknown cpu_branch implementation ID had side effects");
  require(psprecomp_generated_cpu_branch_invoke(
              kImplementationId, nullptr, &untouched, &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71 &&
              untouched.reason == PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
          "invalid cpu_branch invocation arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kSecondImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71 &&
              untouched.reason == PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
          "invalid second-block invocation arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kThirdImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71 &&
              untouched.reason == PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
          "invalid third-block invocation arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kFourthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71 &&
              untouched.reason == PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
          "invalid return-block invocation arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kFifthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid test_jalr caller arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kSixthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid test_jalr entry arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kSeventhImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid second-output-call arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kEighthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid non-ra JALR arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kNinthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid third-output-call arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kTenthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid ordered non-ra JALR arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kEleventhImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid fourth-output-call arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kTwelfthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid rs/rd-alias JALR arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kThirteenthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid fifth-output-call arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kFourteenthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid BLTZAL-return arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kFifteenthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid BLTZAL-caller arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kSixteenthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid BLTZAL-entry arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kSeventeenthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid sixth-output-call arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kEighteenthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid BLTZALL-entry arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kNineteenthImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid seventh-output-call arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kTwentiethImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid BGEZAL-return arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kTwentyFirstImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid BGEZAL-caller arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kTwentySecondImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid BGEZAL-entry arguments reached generated code");
  require(psprecomp_generated_cpu_branch_invoke(
              kTwentyThirdImplementationId, nullptr, &untouched,
              &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
              generated_result == 71,
          "invalid eighth-output-call arguments reached generated code");
}

void exact_second_block_frontiers_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 14U);
    require(pair.compiled.main.pc == kSecondLw &&
                pair.compiled.main.next_pc == kSecondLw + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(10U) == 0U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled cpu_branch lost its exact pre-LW frontier");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 15U);
    require(pair.compiled.main.pc == kSecondLw + 4U &&
                pair.compiled.main.next_pc == kSecondLw + 8U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(10U) == 0U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled cpu_branch lost its exact post-LW/cache frontier");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 17U);
    require(pair.compiled.main.pc == kSecondJal &&
                pair.compiled.main.next_pc == kSecondDelay &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(10U) == kLink &&
                pair.compiled.main.read_gpr(8U) == 0U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 9U,
            "compiled cpu_branch second block lost its pre-JAL frontier");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 18U);
    require(pair.compiled.main.pc == kSecondDelay &&
                pair.compiled.main.next_pc == kSecondTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kSecondJal &&
                pair.compiled.main.read_gpr(31U) == kSecondLink &&
                pair.compiled.main.read_gpr(10U) == kLink &&
                pair.compiled.main.read_gpr(8U) == 0U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 10U,
            "compiled cpu_branch second block lost its JAL delay frontier");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 19U);
    require(pair.compiled.main.pc == kSecondTarget &&
                pair.compiled.main.next_pc == kSecondTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == 2U &&
                pair.compiled.main.read_gpr(10U) == kLink &&
                pair.compiled.main.read_gpr(8U) == 0U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 11U,
            "compiled cpu_branch second block lost its eleven-retire target");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
}

void exact_third_block_frontiers_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 22U);
    require(pair.compiled.main.pc == kThirdLui &&
                pair.compiled.main.next_pc == kThirdLui + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(2U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 3U,
            "compiled cpu_branch third block lost its post-store frontier");
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 23U);
    require(pair.compiled.main.pc == kThirdAddiu &&
                pair.compiled.main.next_pc == kThirdAddiu + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 4U,
            "compiled cpu_branch third block lost its post-LUI frontier");
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 25U);
    require(pair.compiled.main.pc == kThirdJal &&
                pair.compiled.main.next_pc == kThirdJal + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(4U) == kOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled cpu_branch third block lost its pre-output-call frontier");
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 26U);
    require(pair.compiled.main.pc == kThirdDelay &&
                pair.compiled.main.next_pc == kThirdTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kThirdJal &&
                pair.compiled.main.read_gpr(4U) == kOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kThirdLink &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled cpu_branch third block lost its output-call delay frontier");
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 27U);
    require(pair.compiled.main.pc == kThirdTarget &&
                pair.compiled.main.next_pc == kThirdTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(4U) == kOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kThirdLink &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 8U,
            "compiled cpu_branch third block crossed the first output boundary");
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
}

void first_output_boundary_services_and_resumes_exactly() {
  {
    PreparedPair pair;
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "prepared cpu_branch did not expose its first output boundary");
    const auto interpreted = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 28U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
        pcpu::Interpreter{}, pair.compiled_scheduler, 28U,
        pcpu::InstructionTiming{}, nullptr, compiled_boundary);
    require(interpreted.reason == pcpu::StopReason::InstructionBoundary &&
                interpreted.instructions == 27U && interpreted.cycle == 27U &&
                compiled.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBoundary &&
                compiled.scheduler_reason ==
                    pcpu::StopReason::InstructionBoundary &&
                compiled.instructions == 27U && compiled.cycle == 27U &&
                pair.compiled.main.pc == kThirdTarget &&
                pair.compiled.main.next_pc == kThirdTarget + 4U,
            "compiled cpu_branch crossed or missed its first output boundary");

    pcosim::Protocol before_service;
    require(before_service
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 27U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "pre-output interpreter checkpoint was not admitted");
    const auto before_comparison = before_service.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 27U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(before_comparison.equal(),
            "compiled first-output frontier diverged at " +
                before_comparison.field);

    const auto interpreted_output =
        pcorpus::service_cpu_branch_first_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_first_output(pair.compiled);
    constexpr char kFirstLine[] = "jal: ra order: 00000002\n";
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.output_calls == 1U &&
                compiled_output.output_calls == 1U &&
                interpreted_output.transcript == kFirstLine &&
                compiled_output.transcript == kFirstLine &&
                pair.compiled.main.pc == kThirdLink &&
                pair.compiled.main.next_pc == kThirdLink + 4U &&
                pair.compiled.main.read_gpr(2U) == 24U &&
                pair.compiled.main.retired_cycles == 27U,
            "compiled cpu_branch first output was not serviced exactly");

    pcosim::Protocol after_service;
    require(after_service
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 27U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "post-output interpreter checkpoint was not admitted");
    const auto after_comparison = after_service.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 27U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(after_comparison.equal(),
            "compiled first-output service diverged at " +
                after_comparison.field);

    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
        pcpu::Interpreter{}, pair.compiled_scheduler, 1U,
        pcpu::InstructionTiming{}, nullptr, compiled_boundary);
    require(interpreted_resume.reason == pcpu::StopReason::InstructionBudget &&
                interpreted_resume.instructions == 1U &&
                compiled_resume.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                compiled_resume.instructions == 1U &&
                pair.compiled.main.pc == kThirdLink + 4U,
            "compiled dispatcher did not resume after first output service");
    pcosim::Protocol resumed;
    require(resumed
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 28U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "resumed interpreter checkpoint was not admitted");
    const auto resumed_comparison = resumed.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 28U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(resumed_comparison.equal(),
            "compiled post-output resume diverged at " +
                resumed_comparison.field);
  }
  {
    PreparedPair pair;
    auto* boundary = pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(boundary != nullptr, "exact-budget output boundary was unavailable");
    const auto exact_budget = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
        pcpu::Interpreter{}, pair.compiled_scheduler, 27U,
        pcpu::InstructionTiming{}, nullptr, boundary);
    const auto premature =
        pcorpus::service_cpu_branch_first_output(pair.compiled);
    require(exact_budget.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                exact_budget.instructions == 27U &&
                premature.status ==
                    pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
            "exact budget incorrectly serviced the landed output boundary");
    const auto observed = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine, *pair.compiled.memory,
        pcpu::Interpreter{}, pair.compiled_scheduler, 1U,
        pcpu::InstructionTiming{}, nullptr, boundary);
    const auto serviced =
        pcorpus::service_cpu_branch_first_output(pair.compiled);
    require(observed.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBoundary &&
                observed.instructions == 0U && serviced.serviced(),
            "resumed dispatcher did not observe the landed output boundary");
  }
}

void exact_return_block_frontiers_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 4U);
    require(pair.compiled.main.pc == kFourthDelay &&
                pair.compiled.main.next_pc == kFourthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kFourthJr &&
                pair.compiled.main.read_gpr(31U) == kFourthTarget &&
                pair.compiled.main.read_gpr(30U) == kStack &&
                pair.compiled.main.read_gpr(29U) == kStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 4U,
            "compiled JR lost its exact live delay frontier");
    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_resume.reason == pcpu::StopReason::InstructionBudget &&
                interpreted_resume.instructions == 1U &&
                compiled_resume.reason ==
                    pdispatch::CompiledDispatchStopReason::InstructionBudget &&
                compiled_resume.instructions == 1U &&
                compiled_resume.selection_status ==
                    pdispatch::CompiledSelectionStatus::
                        DelayFrontierMismatch &&
                pair.compiled.main.pc == kFourthTarget &&
                pair.compiled.main.next_pc == kFourthTarget + 4U &&
                pair.compiled.main.read_gpr(29U) == kSecondStack,
            "split-budget JR delay did not use the exact interpreter floor");
    pcosim::Protocol resumed;
    require(resumed
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 32U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "split-budget interpreter checkpoint was not admitted");
    const auto comparison = resumed.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 32U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(comparison.equal(),
            "split-budget JR delay fallback diverged at " +
                comparison.field);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 5U);
    require(pair.compiled.main.pc == kFourthTarget &&
                pair.compiled.main.next_pc == kFourthTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == kFourthTarget &&
                pair.compiled.main.read_gpr(30U) == kStack &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 5U,
            "compiled return delay did not reach the caller frontier");
  }
}

void exact_jalr_caller_and_entry_frontiers_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 6U);
    require(pair.compiled.main.pc == kFifthDelay &&
                pair.compiled.main.next_pc == kFifthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kFifthJal &&
                pair.compiled.main.read_gpr(31U) == kFifthLink &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 1U,
            "compiled test_jalr caller lost its JAL delay frontier");
    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_resume.instructions == 1U &&
                compiled_resume.instructions == 1U &&
                compiled_resume.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kSixthEntry &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "split caller delay did not resume through the exact floor");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 7U);
    require(pair.compiled.main.pc == kSixthEntry &&
                pair.compiled.main.next_pc == kSixthEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(31U) == kFifthLink &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 2U,
            "compiled test_jalr caller did not reach the callee");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 13U);
    require(pair.compiled.main.pc == kSixthLw &&
                pair.compiled.main.next_pc == kSixthLw + 4U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kThirdStack &&
                pair.compiled.main.read_gpr(30U) == kThirdStack &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled test_jalr entry lost its pre-LW frontier");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 14U);
    require(pair.compiled.main.pc == kSixthLw + 4U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled test_jalr entry lost its cached LW frontier");
    require_third_block_stack_state(pair.interpreted);
    require_third_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 17U);
    require(pair.compiled.main.pc == kSixthJalr &&
                pair.compiled.main.read_gpr(8U) == kSixthTarget &&
                pair.compiled.main.read_gpr(10U) == kFifthLink &&
                pair.compiled.main.read_gpr(31U) == kFifthLink &&
                summary.compiled.compiled_exit.retired_instructions == 10U,
            "compiled test_jalr entry lost its pre-JALR target");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 18U);
    require(pair.compiled.main.pc == kSixthDelay &&
                pair.compiled.main.next_pc == kSixthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kSixthJalr &&
                pair.compiled.main.read_gpr(31U) == kSixthLink &&
                summary.compiled.compiled_exit.retired_instructions == 11U,
            "compiled JALR lost target-before-link delay semantics");
    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_resume.instructions == 1U &&
                compiled_resume.instructions == 1U &&
                compiled_resume.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kSixthTarget &&
                pair.compiled.main.read_gpr(31U) == 2U &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "split JALR delay did not resume through the exact floor");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 19U);
    require(pair.compiled.main.pc == kSixthTarget &&
                pair.compiled.main.next_pc == kSixthTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == 2U &&
                pair.compiled.main.read_gpr(10U) == kFifthLink &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 12U,
            "compiled JALR delay did not reach its exact target");
    require_third_block_stack_state(pair.interpreted);
    require_third_block_stack_state(pair.compiled);
  }
}

void exact_second_output_call_frontiers_and_service_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 20U);
    require(pair.compiled.main.pc == kSeventhEntry + 4U &&
                pair.compiled.main.next_pc == kSeventhStore &&
                pair.compiled.main.read_gpr(2U) == 2U &&
                pair.compiled.main.read_gpr(31U) == 2U &&
                summary.compiled.compiled_exit.retired_instructions == 1U,
            "compiled second-output continuation lost the incoming link");
    require_third_block_stack_state(pair.interpreted);
    require_third_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 22U);
    require(pair.compiled.main.pc == kSeventhLui &&
                pair.compiled.main.next_pc == kSeventhLui + 4U &&
                pair.compiled.main.read_gpr(31U) == kFifthLink &&
                summary.compiled.compiled_exit.retired_instructions == 3U,
            "compiled second-output continuation lost its cached store");
    require_third_block_stack_state(pair.interpreted, 2U);
    require_third_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 25U);
    require(pair.compiled.main.pc == kSeventhJal &&
                pair.compiled.main.next_pc == kSeventhDelay &&
                pair.compiled.main.read_gpr(4U) == kSecondOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kFifthLink &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled second-output continuation lost its call arguments");
    require_third_block_stack_state(pair.interpreted, 2U);
    require_third_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_first_output(pair, 26U);
    require(pair.compiled.main.pc == kSeventhDelay &&
                pair.compiled.main.next_pc == kSeventhTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kSeventhJal &&
                pair.compiled.main.read_gpr(31U) == kSeventhLink &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled second-output JAL lost its exact delay frontier");
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "split second-output delay lacks its sealed boundary");
    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 2U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 2U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_resume.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_resume.instructions == 1U &&
                compiled_resume.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_resume.instructions == 1U &&
                compiled_resume.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kSeventhTarget &&
                pair.compiled.main.next_pc == kSeventhTarget + 4U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "split second-output delay did not hand off at the exact boundary");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_second_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_second_output(pair.compiled);
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript == compiled_output.transcript &&
                compiled_output.transcript ==
                    "jalr: ra order: 00000002\n",
            "split second-output handoff did not preserve its receipt");
  }
  {
    PreparedPair pair;
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "second-output test did not expose its sealed boundary");
    const auto landed = run_pair_after_first_output(pair, 27U);
    require(pair.compiled.main.pc == kSeventhTarget &&
                pair.compiled.main.next_pc == kSeventhTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(4U) == kSecondOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kSeventhLink &&
                landed.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                landed.compiled.compiled_exit.retired_instructions == 8U,
            "compiled continuation crossed or missed the second output");
    require_third_block_stack_state(pair.interpreted, 2U);
    require_third_block_stack_state(pair.compiled, 2U);

    const auto premature =
        pcorpus::service_cpu_branch_second_output(pair.compiled);
    require(premature.status ==
                pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
            "exact budget incorrectly minted a second-output receipt");
    const auto interpreted_observed = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_observed = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_observed.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_observed.instructions == 0U &&
                compiled_observed.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_observed.instructions == 0U &&
                compiled_observed.cycle == 54U,
            "landed second output was not observed without retirement");

    const auto interpreted_output =
        pcorpus::service_cpu_branch_second_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_second_output(pair.compiled);
    constexpr char kSecondLine[] = "jalr: ra order: 00000002\n";
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.output_calls == 1U &&
                compiled_output.output_calls == 1U &&
                interpreted_output.transcript == kSecondLine &&
                compiled_output.transcript == kSecondLine &&
                compiled_output.transcript.size() == 25U &&
                pair.compiled.main.pc == kSeventhLink &&
                pair.compiled.main.next_pc == kSeventhLink + 4U &&
                pair.compiled.main.read_gpr(2U) == 25U &&
                pair.compiled.main.retired_cycles == 54U,
            "second output was not serviced at its exact fixed policy");
    require_third_block_stack_state(pair.interpreted, 2U);
    require_third_block_stack_state(pair.compiled, 2U);

    pcosim::Protocol serviced;
    require(serviced
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 54U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "second-output interpreter checkpoint was not admitted");
    const auto comparison = serviced.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 54U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(comparison.equal(),
            "compiled second-output service diverged at " +
                comparison.field);
    const auto duplicate =
        pcorpus::service_cpu_branch_second_output(pair.compiled);
    require(duplicate.status ==
                pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced,
            "second output was serviced more than once");
  }
  {
    PreparedPair pair;
    static_cast<void>(run_pair_after_first_output(pair, 27U));
    auto* boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(boundary != nullptr, "wrong-service receipt test lacks boundary");
    const auto observed = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{}, nullptr,
        boundary);
    const auto wrong =
        pcorpus::service_cpu_branch_first_output(pair.compiled);
    const auto consumed =
        pcorpus::service_cpu_branch_second_output(pair.compiled);
    require(observed.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                wrong.status ==
                    pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced &&
                consumed.status ==
                    pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
            "wrong service reused the second-output observation receipt");
  }
}

void exact_nonra_jalr_and_third_output_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair_after_second_output(pair, 1U);
    require(pair.compiled.main.pc == kEighthLw &&
                pair.compiled.main.next_pc == kEighthMove &&
                pair.compiled.main.read_gpr(2U) == 25U &&
                pair.compiled.main.read_gpr(31U) == kEighthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 1U,
            "compiled non-ra path lost the second service result store");
    require_third_block_stack_state(pair.interpreted, 25U);
    require_third_block_stack_state(pair.compiled, 25U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_second_output(pair, 5U);
    require(pair.compiled.main.pc == kEighthJalr &&
                pair.compiled.main.next_pc == kEighthDelay &&
                pair.compiled.main.read_gpr(9U) == kEighthTarget &&
                pair.compiled.main.read_gpr(10U) == kEighthEntry &&
                pair.compiled.main.read_gpr(2U) == 25U &&
                summary.compiled.compiled_exit.retired_instructions == 5U,
            "compiled non-ra JALR lost its materialized target");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_second_output(pair, 6U);
    require(pair.compiled.main.pc == kEighthDelay &&
                pair.compiled.main.next_pc == kEighthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kEighthJalr &&
                pair.compiled.main.read_gpr(2U) == kEighthLink &&
                pair.compiled.main.read_gpr(31U) == kEighthEntry &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled non-ra JALR lost its exact delay frontier");
    const auto interpreted_delay = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_delay = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_delay.instructions == 1U &&
                compiled_delay.instructions == 1U &&
                compiled_delay.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kNinthEntry &&
                pair.compiled.main.next_pc == kNinthEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "split non-ra JALR delay did not use the exact floor");
    const auto interpreted_target = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_target = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_target.instructions == 1U &&
                compiled_target.instructions == 1U &&
                compiled_target.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled_target.implementation_id ==
                    kNinthImplementationId &&
                pair.compiled.main.pc == kNinthMove &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "normal JALR target did not select implementation 309");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_second_output(pair, 10U);
    require(pair.compiled.main.pc == kNinthLui &&
                pair.compiled.main.next_pc == kNinthLui + 4U &&
                pair.compiled.main.read_gpr(31U) == kEighthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 3U,
            "compiled third-output route lost its cached link store");
    require_third_block_stack_state(pair.interpreted, kEighthLink);
    require_third_block_stack_state(pair.compiled, kEighthLink);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_second_output(pair, 13U);
    require(pair.compiled.main.pc == kNinthJal &&
                pair.compiled.main.next_pc == kNinthDelay &&
                pair.compiled.main.read_gpr(4U) == kThirdOutputArgument &&
                pair.compiled.main.read_gpr(5U) == kEighthLink &&
                pair.compiled.main.read_gpr(31U) == kEighthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled third-output route lost its non-ra arguments");
    require_third_block_stack_state(pair.interpreted, kEighthLink);
    require_third_block_stack_state(pair.compiled, kEighthLink);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_second_output(pair, 14U);
    require(pair.compiled.main.pc == kNinthDelay &&
                pair.compiled.main.next_pc == kNinthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kNinthJal &&
                pair.compiled.main.read_gpr(31U) == kNinthLink &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled third-output JAL lost its delay frontier");
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "split third-output delay lacks its sealed boundary");
    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 2U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 2U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_resume.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_resume.instructions == 1U &&
                compiled_resume.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_resume.instructions == 1U &&
                compiled_resume.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kNinthTarget &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU,
            "split third-output delay did not preserve its boundary handoff");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_third_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_third_output(pair.compiled);
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript == compiled_output.transcript &&
                compiled_output.transcript ==
                    "jalr: non-ra: 08804420\n",
            "split third-output handoff did not service exactly");
  }
  {
    PreparedPair pair;
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "third-output exact-budget test lacks its sealed boundary");
    const auto landed = run_pair_after_second_output(pair, 15U, true);
    require(pair.compiled.main.pc == kNinthTarget &&
                pair.compiled.main.next_pc == kNinthTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(4U) == kThirdOutputArgument &&
                pair.compiled.main.read_gpr(5U) == kEighthLink &&
                pair.compiled.main.read_gpr(31U) == kNinthLink &&
                landed.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                landed.compiled.compiled_exit.retired_instructions == 8U,
            "compiled non-ra route crossed or missed the third output");
    const auto premature =
        pcorpus::service_cpu_branch_third_output(pair.compiled);
    require(premature.status ==
                pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
            "exact budget incorrectly minted a third-output receipt");
    const auto interpreted_observed = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_observed = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_observed.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_observed.instructions == 0U &&
                compiled_observed.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_observed.instructions == 0U &&
                compiled_observed.cycle == 69U,
            "landed third output was not observed without retirement");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_third_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_third_output(pair.compiled);
    constexpr char kThirdLine[] = "jalr: non-ra: 08804420\n";
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript == kThirdLine &&
                compiled_output.transcript == kThirdLine &&
                compiled_output.transcript.size() == 23U &&
                pair.compiled.main.pc == kNinthLink &&
                pair.compiled.main.next_pc == kNinthLink + 4U &&
                pair.compiled.main.read_gpr(2U) == 23U &&
                pair.compiled.main.retired_cycles == 69U,
            "third output was not serviced at its exact fixed policy");
    require_third_block_stack_state(pair.interpreted, kEighthLink);
    require_third_block_stack_state(pair.compiled, kEighthLink);
    pcosim::Protocol serviced;
    require(serviced
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 69U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "third-output interpreter checkpoint was not admitted");
    const auto comparison = serviced.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 69U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(comparison.equal(),
            "compiled third-output service diverged at " +
                comparison.field);
    const auto duplicate =
        pcorpus::service_cpu_branch_third_output(pair.compiled);
    require(duplicate.status ==
                pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced,
            "third output was serviced more than once");
  }
}

void exact_ordered_nonra_jalr_and_fourth_output_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair_after_third_output(pair, 1U);
    require(pair.compiled.main.pc == kTenthLw &&
                pair.compiled.main.next_pc == kTenthMove &&
                pair.compiled.main.read_gpr(2U) == 23U &&
                pair.compiled.main.read_gpr(31U) == kTenthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 1U,
            "compiled ordered non-ra path lost the third service result");
    require_third_block_stack_state(pair.interpreted, 23U);
    require_third_block_stack_state(pair.compiled, 23U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_third_output(pair, 5U);
    require(pair.compiled.main.pc == kTenthJalr &&
                pair.compiled.main.next_pc == kTenthDelay &&
                pair.compiled.main.read_gpr(9U) == kTenthTarget &&
                pair.compiled.main.read_gpr(10U) == kTenthEntry &&
                pair.compiled.main.read_gpr(2U) == 23U &&
                summary.compiled.compiled_exit.retired_instructions == 5U,
            "compiled ordered non-ra JALR lost its materialized target");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_third_output(pair, 6U);
    require(pair.compiled.main.pc == kTenthDelay &&
                pair.compiled.main.next_pc == kTenthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kTenthJalr &&
                pair.compiled.main.read_gpr(2U) == kTenthLink &&
                pair.compiled.main.read_gpr(31U) == kTenthEntry &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled ordered non-ra JALR lost its link frontier");
    const auto interpreted_delay = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_delay = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_delay.instructions == 1U &&
                compiled_delay.instructions == 1U &&
                compiled_delay.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kEleventhEntry &&
                pair.compiled.main.next_pc == kEleventhEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(2U) == 1U &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "split ordered JALR delay did not overwrite its v0 link");
    const auto interpreted_target = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_target = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_target.instructions == 1U &&
                compiled_target.instructions == 1U &&
                compiled_target.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled_target.implementation_id ==
                    kEleventhImplementationId &&
                pair.compiled.main.pc == kEleventhMove &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "ordered JALR target did not select implementation 311");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_third_output(pair, 7U);
    require(pair.compiled.main.pc == kEleventhEntry &&
                pair.compiled.main.next_pc == kEleventhEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(2U) == 1U &&
                pair.compiled.main.read_gpr(31U) == kTenthEntry &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled ordered JALR did not finish at its normal target");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_third_output(pair, 10U);
    require(pair.compiled.main.pc == kEleventhLui &&
                pair.compiled.main.next_pc == kEleventhLui + 4U &&
                pair.compiled.main.read_gpr(2U) == 1U &&
                pair.compiled.main.read_gpr(31U) == kTenthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 3U,
            "compiled fourth-output route lost its ordered result store");
    require_third_block_stack_state(pair.interpreted, 1U);
    require_third_block_stack_state(pair.compiled, 1U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_third_output(pair, 13U);
    require(pair.compiled.main.pc == kEleventhJal &&
                pair.compiled.main.next_pc == kEleventhDelay &&
                pair.compiled.main.read_gpr(4U) == kFourthOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 1U &&
                pair.compiled.main.read_gpr(31U) == kTenthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled fourth-output route lost its ordered arguments");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_third_output(pair, 14U);
    require(pair.compiled.main.pc == kEleventhDelay &&
                pair.compiled.main.next_pc == kEleventhTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kEleventhJal &&
                pair.compiled.main.read_gpr(31U) == kEleventhLink &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled fourth-output JAL lost its delay frontier");
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "split fourth-output delay lacks its sealed boundary");
    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 2U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 2U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_resume.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_resume.instructions == 1U &&
                compiled_resume.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_resume.instructions == 1U &&
                compiled_resume.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kEleventhTarget &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU,
            "split fourth-output delay did not preserve its boundary handoff");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_fourth_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_fourth_output(pair.compiled);
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript == compiled_output.transcript &&
                compiled_output.transcript ==
                    "jalr: non-ra order: 00000001\n",
            "split fourth-output handoff did not service exactly");
  }
  {
    PreparedPair pair;
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "fourth-output exact-budget test lacks its sealed boundary");
    const auto landed = run_pair_after_third_output(pair, 15U, true);
    require(pair.compiled.main.pc == kEleventhTarget &&
                pair.compiled.main.next_pc == kEleventhTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(4U) == kFourthOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 1U &&
                pair.compiled.main.read_gpr(31U) == kEleventhLink &&
                landed.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                landed.compiled.compiled_exit.retired_instructions == 8U,
            "compiled ordered route crossed or missed the fourth output");
    const auto premature =
        pcorpus::service_cpu_branch_fourth_output(pair.compiled);
    require(premature.status ==
                pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
            "exact budget incorrectly minted a fourth-output receipt");
    const auto interpreted_observed = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_observed = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_observed.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_observed.instructions == 0U &&
                compiled_observed.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_observed.instructions == 0U &&
                compiled_observed.cycle == 84U,
            "landed fourth output was not observed without retirement");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_fourth_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_fourth_output(pair.compiled);
    constexpr char kFourthLine[] =
        "jalr: non-ra order: 00000001\n";
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript == kFourthLine &&
                compiled_output.transcript == kFourthLine &&
                compiled_output.transcript.size() == 29U &&
                pair.compiled.main.pc == kEleventhLink &&
                pair.compiled.main.next_pc == kEleventhLink + 4U &&
                pair.compiled.main.read_gpr(2U) == 29U &&
                pair.compiled.main.retired_cycles == 84U,
            "fourth output was not serviced at its exact fixed policy");
    require_third_block_stack_state(pair.interpreted, 1U);
    require_third_block_stack_state(pair.compiled, 1U);
    pcosim::Protocol serviced;
    require(serviced
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 84U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "fourth-output interpreter checkpoint was not admitted");
    const auto comparison = serviced.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 84U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(comparison.equal(),
            "compiled fourth-output service diverged at " +
                comparison.field);
    const auto duplicate =
        pcorpus::service_cpu_branch_fourth_output(pair.compiled);
    require(duplicate.status ==
                pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced,
            "fourth output was serviced more than once");
  }
}

void exact_alias_jalr_and_fifth_output_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fourth_output(pair, 1U);
    require(pair.compiled.main.pc == kTwelfthLw &&
                pair.compiled.main.next_pc == kTwelfthMove &&
                pair.compiled.main.read_gpr(2U) == 29U &&
                pair.compiled.main.read_gpr(31U) == kTwelfthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 1U,
            "compiled alias path lost the fourth service result");
    require_third_block_stack_state(pair.interpreted, 29U);
    require_third_block_stack_state(pair.compiled, 29U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fourth_output(pair, 5U);
    require(pair.compiled.main.pc == kTwelfthJalr &&
                pair.compiled.main.next_pc == kTwelfthDelay &&
                pair.compiled.main.read_gpr(8U) == kTwelfthTarget &&
                pair.compiled.main.read_gpr(10U) == kTwelfthEntry &&
                pair.compiled.main.read_gpr(2U) == 29U &&
                summary.compiled.compiled_exit.retired_instructions == 5U,
            "compiled alias JALR lost its pre-write source target");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fourth_output(pair, 6U);
    require(pair.compiled.main.pc == kTwelfthDelay &&
                pair.compiled.main.next_pc == kTwelfthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kTwelfthJalr &&
                pair.compiled.main.read_gpr(8U) == kTwelfthLink &&
                pair.compiled.main.read_gpr(2U) == 29U &&
                pair.compiled.main.read_gpr(31U) == kTwelfthEntry &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled alias JALR did not retain old target and new link");
    const auto interpreted_delay = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_delay = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_delay.instructions == 1U &&
                compiled_delay.instructions == 1U &&
                compiled_delay.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kThirteenthEntry &&
                pair.compiled.main.next_pc == kThirteenthEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(8U) == kTwelfthLink &&
                pair.compiled.main.read_gpr(2U) == 29U &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "split alias JALR delay followed its link instead of old target");
    const auto interpreted_target = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_target = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_target.instructions == 1U &&
                compiled_target.instructions == 1U &&
                compiled_target.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled_target.implementation_id ==
                    kThirteenthImplementationId &&
                pair.compiled.main.pc == kThirteenthMove &&
                pair.compiled.main.read_gpr(2U) == 2U &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "alias JALR target did not select implementation 313");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fourth_output(pair, 7U);
    require(pair.compiled.main.pc == kThirteenthEntry &&
                pair.compiled.main.next_pc == kThirteenthEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(8U) == kTwelfthLink &&
                pair.compiled.main.read_gpr(2U) == 29U &&
                pair.compiled.main.read_gpr(31U) == kTwelfthEntry &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled alias JALR did not finish at its old-source target");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fourth_output(pair, 10U);
    require(pair.compiled.main.pc == kThirteenthLui &&
                pair.compiled.main.next_pc == kThirteenthLui + 4U &&
                pair.compiled.main.read_gpr(2U) == 2U &&
                pair.compiled.main.read_gpr(8U) == kTwelfthLink &&
                pair.compiled.main.read_gpr(31U) == kTwelfthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 3U,
            "compiled fifth-output route lost its alias result store");
    require_third_block_stack_state(pair.interpreted, 2U);
    require_third_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fourth_output(pair, 13U);
    require(pair.compiled.main.pc == kThirteenthJal &&
                pair.compiled.main.next_pc == kThirteenthDelay &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(4U) == kFifthOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(29U) == kThirdStack &&
                pair.compiled.main.read_gpr(30U) == kThirdStack &&
                pair.compiled.main.read_gpr(31U) == kTwelfthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled fifth-output route lost its alias arguments");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fourth_output(pair, 14U);
    require(pair.compiled.main.pc == kThirteenthDelay &&
                pair.compiled.main.next_pc == kThirteenthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kThirteenthJal &&
                pair.compiled.main.read_gpr(31U) == kThirteenthLink &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled fifth-output JAL lost its ADDU delay frontier");
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "split fifth-output delay lacks its sealed boundary");
    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 2U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 2U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_resume.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_resume.instructions == 1U &&
                compiled_resume.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_resume.instructions == 1U &&
                compiled_resume.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kThirteenthTarget &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(29U) == kThirdStack,
            "split fifth-output ADDU delay lost its boundary handoff");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_fifth_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_fifth_output(pair.compiled);
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript == compiled_output.transcript &&
                compiled_output.transcript ==
                    "jalr: rs/rd match: 00000002\n",
            "split fifth-output handoff did not service exactly");
  }
  {
    PreparedPair pair;
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "fifth-output exact-budget test lacks its sealed boundary");
    const auto landed = run_pair_after_fourth_output(pair, 15U, true);
    require(pair.compiled.main.pc == kThirteenthTarget &&
                pair.compiled.main.next_pc == kThirteenthTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(4U) == kFifthOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(8U) == kTwelfthLink &&
                pair.compiled.main.read_gpr(31U) == kThirteenthLink &&
                landed.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                landed.compiled.compiled_exit.retired_instructions == 8U,
            "compiled alias route crossed or missed the fifth output");
    const auto premature =
        pcorpus::service_cpu_branch_fifth_output(pair.compiled);
    require(premature.status ==
                pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
            "exact budget incorrectly minted a fifth-output receipt");
    const auto interpreted_observed = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_observed = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_observed.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_observed.instructions == 0U &&
                compiled_observed.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_observed.instructions == 0U &&
                compiled_observed.cycle == 99U,
            "landed fifth output was not observed without retirement");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_fifth_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_fifth_output(pair.compiled);
    constexpr char kFifthLine[] =
        "jalr: rs/rd match: 00000002\n";
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript == kFifthLine &&
                compiled_output.transcript == kFifthLine &&
                compiled_output.transcript.size() == 28U &&
                pair.compiled.main.pc == kThirteenthLink &&
                pair.compiled.main.next_pc == kThirteenthLink + 4U &&
                pair.compiled.main.read_gpr(2U) == 28U &&
                pair.compiled.main.retired_cycles == 99U,
            "fifth output was not serviced at its exact fixed policy");
    require_third_block_stack_state(pair.interpreted, 2U);
    require_third_block_stack_state(pair.compiled, 2U);
    pcosim::Protocol serviced;
    require(serviced
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 99U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "fifth-output interpreter checkpoint was not admitted");
    const auto comparison = serviced.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 99U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(comparison.equal(),
            "compiled fifth-output service diverged at " +
                comparison.field);
    const auto duplicate =
        pcorpus::service_cpu_branch_fifth_output(pair.compiled);
    require(duplicate.status ==
                pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced,
            "fifth output was serviced more than once");
  }
}

void exact_bltzal_and_sixth_output_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 1U);
    require(pair.compiled.main.pc == kFourteenthLoadFp &&
                pair.compiled.main.read_gpr(2U) == 28U &&
                pair.compiled.main.read_gpr(31U) == kFourteenthTarget &&
                summary.compiled.compiled_exit.retired_instructions == 1U,
            "compiled BLTZAL return lost the fifth service result or caller");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 3U);
    require(pair.compiled.main.pc == kFourteenthJr &&
                pair.compiled.main.next_pc == kFourteenthDelay &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                pair.compiled.main.read_gpr(30U) == kStack &&
                pair.compiled.main.read_gpr(31U) == kFourteenthTarget &&
                summary.compiled.compiled_exit.retired_instructions == 3U,
            "compiled BLTZAL return lost its restored stack frontier");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 4U);
    require(pair.compiled.main.pc == kFourteenthDelay &&
                pair.compiled.main.next_pc == kFourteenthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kFourteenthJr &&
                pair.compiled.main.read_gpr(29U) == kSecondStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 4U,
            "compiled BLTZAL return lost its shared JR delay frontier");
    const auto interpreted_delay = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_delay = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_delay.instructions == 1U &&
                compiled_delay.instructions == 1U &&
                compiled_delay.selection_status ==
                    pdispatch::CompiledSelectionStatus::
                        DelayFrontierMismatch &&
                pair.compiled.main.pc == kFifteenthEntry &&
                pair.compiled.main.next_pc == kFifteenthEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(29U) == kThirdStack &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "shared BLTZAL-entry word did not use the JR interpreter floor");
    const auto interpreted_caller = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_caller = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_caller.instructions == 1U &&
                compiled_caller.instructions == 1U &&
                compiled_caller.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled_caller.implementation_id ==
                    kFifteenthImplementationId &&
                pair.compiled.main.pc == kFifteenthDelay &&
                pair.compiled.main.next_pc == kFifteenthTarget &&
                pair.compiled.main.read_gpr(31U) == kFifteenthLink &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "BLTZAL caller was not selected after the shared JR delay");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 5U);
    require(pair.compiled.main.pc == kFifteenthEntry &&
                pair.compiled.main.next_pc == kFifteenthEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(29U) == kThirdStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 5U,
            "compiled BLTZAL return did not reach its caller");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 6U);
    require(pair.compiled.main.pc == kFifteenthDelay &&
                pair.compiled.main.next_pc == kFifteenthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kFifteenthEntry &&
                pair.compiled.main.read_gpr(31U) == kFifteenthLink &&
                summary.compiled.compiled_exit.retired_instructions == 1U,
            "compiled BLTZAL caller lost its JAL delay frontier");
    const auto interpreted_delay = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_delay = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_delay.instructions == 1U &&
                compiled_delay.instructions == 1U &&
                compiled_delay.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kSixteenthEntry &&
                !pair.compiled.main.in_delay_slot &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "BLTZAL caller delay did not use the interpreter floor");
    const auto interpreted_entry = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_entry = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_entry.instructions == 1U &&
                compiled_entry.instructions == 1U &&
                compiled_entry.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled_entry.implementation_id ==
                    kSixteenthImplementationId &&
                pair.compiled.main.pc == kSixteenthStoreRa &&
                pair.compiled.main.read_gpr(29U) == kFourthStack &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "normal shared entry did not select implementation 316");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 7U);
    require(pair.compiled.main.pc == kSixteenthEntry &&
                pair.compiled.main.next_pc == kSixteenthEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(31U) == kFifteenthLink &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 2U,
            "compiled BLTZAL caller did not reach the normal shared entry");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 14U);
    require(pair.compiled.main.pc == kSixteenthMove &&
                pair.compiled.main.next_pc == kSixteenthLiT0 &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(29U) == kFourthStack &&
                pair.compiled.main.read_gpr(30U) == kFourthStack &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled BLTZAL entry lost its cached -1 result");
    require_fourth_block_stack_state(pair.interpreted);
    require_fourth_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 17U);
    require(pair.compiled.main.pc == kSixteenthDelay &&
                pair.compiled.main.next_pc == kSixteenthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc ==
                    kSixteenthBltzal &&
                pair.compiled.main.read_gpr(8U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(10U) == kFifteenthLink &&
                pair.compiled.main.read_gpr(31U) == kSixteenthLink &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 10U,
            "compiled BLTZAL lost its taken link-before-delay frontier");
    const auto interpreted_delay = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_delay = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_delay.instructions == 1U &&
                compiled_delay.instructions == 1U &&
                compiled_delay.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kSeventeenthEntry &&
                pair.compiled.main.next_pc == kSeventeenthEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(31U) == 2U &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "split BLTZAL delay did not overwrite its unconditional link");
    const auto interpreted_target = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_target = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_target.instructions == 1U &&
                compiled_target.instructions == 1U &&
                compiled_target.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled_target.implementation_id ==
                    kSeventeenthImplementationId &&
                pair.compiled.main.pc == kSeventeenthMove &&
                pair.compiled.main.read_gpr(2U) == 2U &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "BLTZAL target did not select implementation 317");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 18U);
    require(pair.compiled.main.pc == kSeventeenthEntry &&
                pair.compiled.main.next_pc == kSeventeenthEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(31U) == 2U &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 11U,
            "compiled BLTZAL entry did not finish at its taken target");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 21U);
    require(pair.compiled.main.pc == kSeventeenthLui &&
                pair.compiled.main.read_gpr(2U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kFifteenthLink &&
                summary.compiled.compiled_exit.retired_instructions == 3U,
            "compiled sixth-output route lost its result store");
    require_fourth_block_stack_state(pair.interpreted, 2U);
    require_fourth_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 24U);
    require(pair.compiled.main.pc == kSeventeenthJal &&
                pair.compiled.main.next_pc == kSeventeenthDelay &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(4U) == kSixthOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kFifteenthLink &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled sixth-output route lost its fixed arguments");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_fifth_output(pair, 25U);
    require(pair.compiled.main.pc == kSeventeenthDelay &&
                pair.compiled.main.next_pc == kSeventeenthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kSeventeenthJal &&
                pair.compiled.main.read_gpr(31U) == kSeventeenthLink &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled sixth-output JAL lost its delay frontier");
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "split sixth-output delay lacks its sealed boundary");
    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 2U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 2U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_resume.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_resume.instructions == 1U &&
                compiled_resume.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_resume.instructions == 1U &&
                compiled_resume.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kSeventeenthTarget &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU,
            "split sixth-output delay lost its sealed boundary handoff");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_sixth_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_sixth_output(pair.compiled);
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript ==
                    compiled_output.transcript &&
                compiled_output.transcript ==
                    "bltzal: ra order: 00000002\n",
            "split sixth-output handoff did not service exactly");
  }
  {
    PreparedPair pair;
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "sixth-output exact-budget test lacks its sealed boundary");
    const auto landed = run_pair_after_fifth_output(pair, 26U, true);
    require(pair.compiled.main.pc == kSeventeenthTarget &&
                pair.compiled.main.next_pc == kSeventeenthTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(4U) == kSixthOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kSeventeenthLink &&
                pair.compiled.main.read_gpr(29U) == kFourthStack &&
                pair.compiled.main.read_gpr(30U) == kFourthStack &&
                landed.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                landed.compiled.compiled_exit.retired_instructions == 8U,
            "compiled BLTZAL route crossed or missed the sixth output");
    const auto premature =
        pcorpus::service_cpu_branch_sixth_output(pair.compiled);
    require(premature.status ==
                pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
            "exact budget incorrectly minted a sixth-output receipt");
    const auto interpreted_observed = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_observed = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_observed.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_observed.instructions == 0U &&
                compiled_observed.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_observed.instructions == 0U &&
                compiled_observed.cycle == 125U,
            "landed sixth output was not observed without retirement");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_sixth_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_sixth_output(pair.compiled);
    constexpr char kSixthLine[] =
        "bltzal: ra order: 00000002\n";
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript == kSixthLine &&
                compiled_output.transcript == kSixthLine &&
                compiled_output.transcript.size() == 27U &&
                pair.compiled.main.pc == kSeventeenthLink &&
                pair.compiled.main.next_pc == kSeventeenthLink + 4U &&
                pair.compiled.main.read_gpr(2U) == 27U &&
                pair.compiled.main.retired_cycles == 125U,
            "sixth output was not serviced at its exact fixed policy");
    require_fourth_block_stack_state(pair.interpreted, 2U);
    require_fourth_block_stack_state(pair.compiled, 2U);
    pcosim::Protocol serviced;
    require(serviced
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 125U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "sixth-output interpreter checkpoint was not admitted");
    const auto comparison = serviced.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 125U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(comparison.equal(),
            "compiled sixth-output service diverged at " +
                comparison.field);
    const auto duplicate =
        pcorpus::service_cpu_branch_sixth_output(pair.compiled);
    require(duplicate.status ==
                pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced,
            "sixth output was serviced more than once");
  }
}

void exact_bltzall_and_seventh_output_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair_after_sixth_output(pair, 1U);
    require(pair.compiled.main.pc == kEighteenthLw &&
                pair.compiled.main.read_gpr(2U) == 27U &&
                pair.compiled.main.read_gpr(31U) == kEighteenthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 1U,
            "compiled BLTZALL route lost the sixth service result");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_sixth_output(pair, 4U);
    require(pair.compiled.main.pc == kEighteenthBltzall &&
                pair.compiled.main.next_pc == kEighteenthDelay &&
                pair.compiled.main.read_gpr(8U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(10U) == kEighteenthEntry &&
                pair.compiled.main.read_gpr(31U) == kEighteenthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 4U,
            "compiled BLTZALL route lost its pre-call frontier");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_sixth_output(pair, 5U);
    require(pair.compiled.main.pc == kEighteenthDelay &&
                pair.compiled.main.next_pc == kEighteenthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc ==
                    kEighteenthBltzall &&
                pair.compiled.main.read_gpr(31U) == kEighteenthLink &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 5U,
            "compiled BLTZALL lost its taken link-before-delay frontier");
    const auto interpreted_delay = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_delay = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_delay.instructions == 1U &&
                compiled_delay.instructions == 1U &&
                compiled_delay.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kNineteenthEntry &&
                pair.compiled.main.next_pc == kNineteenthEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(31U) == 2U &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "split BLTZALL delay did not use the interpreter floor");
    const auto interpreted_target = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_target = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_target.instructions == 1U &&
                compiled_target.instructions == 1U &&
                compiled_target.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled_target.implementation_id ==
                    kNineteenthImplementationId &&
                pair.compiled.main.pc == kNineteenthMove &&
                pair.compiled.main.read_gpr(2U) == 2U &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "BLTZALL target did not select implementation 319");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_sixth_output(pair, 6U);
    require(pair.compiled.main.pc == kNineteenthEntry &&
                pair.compiled.main.next_pc == kNineteenthEntry + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(31U) == 2U &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled BLTZALL did not finish at its taken target");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_sixth_output(pair, 9U);
    require(pair.compiled.main.pc == kNineteenthLui &&
                pair.compiled.main.read_gpr(2U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kEighteenthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 3U,
            "compiled seventh-output route lost its result store");
    require_fourth_block_stack_state(pair.interpreted, 2U);
    require_fourth_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_sixth_output(pair, 12U);
    require(pair.compiled.main.pc == kNineteenthJal &&
                pair.compiled.main.next_pc == kNineteenthDelay &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(4U) ==
                    kSeventhOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kEighteenthEntry &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled seventh-output route lost its fixed arguments");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_sixth_output(pair, 13U);
    require(pair.compiled.main.pc == kNineteenthDelay &&
                pair.compiled.main.next_pc == kNineteenthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kNineteenthJal &&
                pair.compiled.main.read_gpr(31U) == kNineteenthLink &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled seventh-output JAL lost its delay frontier");
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "split seventh-output delay lacks its sealed boundary");
    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 2U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 2U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_resume.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_resume.instructions == 1U &&
                compiled_resume.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_resume.instructions == 1U &&
                compiled_resume.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kNineteenthTarget &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U,
            "split seventh-output delay lost its sealed boundary handoff");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_seventh_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_seventh_output(pair.compiled);
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript ==
                    compiled_output.transcript &&
                compiled_output.transcript ==
                    "bltzall: ra order: 00000002\n",
            "split seventh-output handoff did not service exactly");
  }
  {
    PreparedPair pair;
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "seventh-output exact-budget test lacks its sealed boundary");
    const auto landed = run_pair_after_sixth_output(pair, 14U, true);
    require(pair.compiled.main.pc == kNineteenthTarget &&
                pair.compiled.main.next_pc == kNineteenthTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(4U) ==
                    kSeventhOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kNineteenthLink &&
                pair.compiled.main.read_gpr(29U) == kFourthStack &&
                pair.compiled.main.read_gpr(30U) == kFourthStack &&
                landed.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                landed.compiled.compiled_exit.retired_instructions == 8U,
            "compiled BLTZALL route crossed or missed the seventh output");
    const auto premature =
        pcorpus::service_cpu_branch_seventh_output(pair.compiled);
    require(premature.status ==
                pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
            "exact budget incorrectly minted a seventh-output receipt");
    const auto interpreted_observed = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_observed = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_observed.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_observed.instructions == 0U &&
                compiled_observed.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_observed.instructions == 0U &&
                compiled_observed.cycle == 139U,
            "landed seventh output was not observed without retirement");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_seventh_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_seventh_output(pair.compiled);
    constexpr char kSeventhLine[] =
        "bltzall: ra order: 00000002\n";
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript == kSeventhLine &&
                compiled_output.transcript == kSeventhLine &&
                compiled_output.transcript.size() == 28U &&
                pair.compiled.main.pc == kNineteenthLink &&
                pair.compiled.main.next_pc == kNineteenthLink + 4U &&
                pair.compiled.main.read_gpr(2U) == 28U &&
                pair.compiled.main.retired_cycles == 139U,
            "seventh output was not serviced at its exact fixed policy");
    require_fourth_block_stack_state(pair.interpreted, 2U);
    require_fourth_block_stack_state(pair.compiled, 2U);
    pcosim::Protocol serviced;
    require(serviced
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 139U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "seventh-output interpreter checkpoint was not admitted");
    const auto comparison = serviced.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 139U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(comparison.equal(),
            "compiled seventh-output service diverged at " +
                comparison.field);
    const auto duplicate =
        pcorpus::service_cpu_branch_seventh_output(pair.compiled);
    require(duplicate.status ==
                pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced,
            "seventh output was serviced more than once");
  }
}

void exact_bgezal_and_eighth_output_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair_after_seventh_output(pair, 4U);
    require(pair.compiled.main.pc == kTwentiethDelay &&
                pair.compiled.main.next_pc == kTwentiethTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kTwentiethJr &&
                pair.compiled.main.read_gpr(29U) == kThirdStack &&
                pair.compiled.main.read_gpr(30U) == kStack &&
                pair.compiled.main.read_gpr(31U) == kTwentiethTarget &&
                summary.compiled.compiled_exit.retired_instructions == 4U,
            "compiled BGEZAL return lost its shared JR delay frontier");
    const auto interpreted_delay = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_delay = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_delay.instructions == 1U &&
                compiled_delay.instructions == 1U &&
                compiled_delay.selection_status ==
                    pdispatch::CompiledSelectionStatus::
                        DelayFrontierMismatch &&
                pair.compiled.main.pc == kTwentyFirstEntry &&
                pair.compiled.main.read_gpr(29U) == kFourthStack &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "shared BGEZAL-entry word did not use the JR interpreter floor");
    const auto interpreted_caller = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_caller = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_caller.instructions == 1U &&
                compiled_caller.instructions == 1U &&
                compiled_caller.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled_caller.implementation_id ==
                    kTwentyFirstImplementationId &&
                pair.compiled.main.pc == kTwentyFirstDelay &&
                pair.compiled.main.read_gpr(31U) == kTwentyFirstLink &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "BGEZAL caller was not selected after the shared JR delay");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_seventh_output(pair, 6U);
    require(pair.compiled.main.pc == kTwentyFirstDelay &&
                pair.compiled.main.next_pc == kTwentyFirstTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc ==
                    kTwentyFirstEntry &&
                pair.compiled.main.read_gpr(31U) == kTwentyFirstLink &&
                summary.compiled.compiled_exit.retired_instructions == 1U,
            "compiled BGEZAL caller lost its JAL delay frontier");
    const auto interpreted_delay = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_delay = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_delay.instructions == 1U &&
                compiled_delay.instructions == 1U &&
                compiled_delay.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kTwentySecondEntry &&
                !pair.compiled.main.in_delay_slot &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "BGEZAL caller delay did not use the interpreter floor");
    const auto interpreted_entry = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_entry = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_entry.instructions == 1U &&
                compiled_entry.instructions == 1U &&
                compiled_entry.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled_entry.implementation_id ==
                    kTwentySecondImplementationId &&
                pair.compiled.main.pc == kTwentySecondStoreRa &&
                pair.compiled.main.read_gpr(29U) == kFifthStack &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "normal shared entry did not select implementation 322");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_seventh_output(pair, 16U);
    require(pair.compiled.main.pc == kTwentySecondBgezal &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(8U) == 0U &&
                pair.compiled.main.read_gpr(10U) == kTwentyFirstLink &&
                pair.compiled.main.read_gpr(31U) == kTwentyFirstLink &&
                summary.compiled.compiled_exit.retired_instructions == 9U,
            "compiled BGEZAL entry lost its nonnegative source frontier");
    require_fifth_block_stack_state(pair.interpreted);
    require_fifth_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_seventh_output(pair, 17U);
    require(pair.compiled.main.pc == kTwentySecondDelay &&
                pair.compiled.main.next_pc == kTwentySecondTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc ==
                    kTwentySecondBgezal &&
                pair.compiled.main.read_gpr(31U) == kTwentySecondLink &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 10U,
            "compiled BGEZAL lost its taken link-before-delay frontier");
    const auto interpreted_delay = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_delay = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_delay.instructions == 1U &&
                compiled_delay.instructions == 1U &&
                compiled_delay.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kTwentyThirdEntry &&
                pair.compiled.main.read_gpr(31U) == 2U &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "split BGEZAL delay did not overwrite its unconditional link");
    const auto interpreted_target = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled_target = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted_target.instructions == 1U &&
                compiled_target.instructions == 1U &&
                compiled_target.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled_target.implementation_id ==
                    kTwentyThirdImplementationId &&
                pair.compiled.main.pc == kTwentyThirdMove &&
                pair.compiled.main.read_gpr(2U) == 2U &&
                pcpu::same_cpu_state(pair.interpreted.main,
                                     pair.compiled.main),
            "BGEZAL target did not select implementation 323");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_seventh_output(pair, 21U);
    require(pair.compiled.main.pc == kTwentyThirdLui &&
                pair.compiled.main.read_gpr(2U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kTwentyFirstLink &&
                summary.compiled.compiled_exit.retired_instructions == 3U,
            "compiled eighth-output route lost its result store");
    require_fifth_block_stack_state(pair.interpreted, 2U);
    require_fifth_block_stack_state(pair.compiled, 2U);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_seventh_output(pair, 24U);
    require(pair.compiled.main.pc == kTwentyThirdJal &&
                pair.compiled.main.next_pc == kTwentyThirdDelay &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(4U) ==
                    kEighthOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kTwentyFirstLink &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled eighth-output route lost its fixed arguments");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_seventh_output(pair, 25U);
    require(pair.compiled.main.pc == kTwentyThirdDelay &&
                pair.compiled.main.next_pc == kTwentyThirdTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kTwentyThirdJal &&
                pair.compiled.main.read_gpr(31U) == kTwentyThirdLink &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled eighth-output JAL lost its delay frontier");
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "split eighth-output delay lacks its sealed boundary");
    const auto interpreted_resume = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 2U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_resume = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 2U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_resume.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_resume.instructions == 1U &&
                compiled_resume.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_resume.instructions == 1U &&
                compiled_resume.selection_status ==
                    pdispatch::CompiledSelectionStatus::NoEntry &&
                pair.compiled.main.pc == kTwentyThirdTarget &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU,
            "split eighth-output delay lost its sealed boundary handoff");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_eighth_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_eighth_output(pair.compiled);
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript ==
                    compiled_output.transcript &&
                compiled_output.transcript ==
                    "bgezal: ra order: 00000002\n",
            "split eighth-output handoff did not service exactly");
  }
  {
    PreparedPair pair;
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "eighth-output exact-budget test lacks its sealed boundary");
    const auto landed = run_pair_after_seventh_output(pair, 26U, true);
    require(pair.compiled.main.pc == kTwentyThirdTarget &&
                pair.compiled.main.next_pc == kTwentyThirdTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                pair.compiled.main.read_gpr(4U) ==
                    kEighthOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kTwentyThirdLink &&
                pair.compiled.main.read_gpr(29U) == kFifthStack &&
                pair.compiled.main.read_gpr(30U) == kFifthStack &&
                landed.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                landed.compiled.compiled_exit.retired_instructions == 8U,
            "compiled BGEZAL route crossed or missed the eighth output");
    const auto premature =
        pcorpus::service_cpu_branch_eighth_output(pair.compiled);
    require(premature.status ==
                pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
            "exact budget incorrectly minted an eighth-output receipt");
    const auto interpreted_observed = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_observed = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_observed.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_observed.instructions == 0U &&
                compiled_observed.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_observed.instructions == 0U &&
                compiled_observed.cycle == 165U,
            "landed eighth output was not observed without retirement");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_eighth_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_eighth_output(pair.compiled);
    constexpr char kEighthLine[] =
        "bgezal: ra order: 00000002\n";
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript == kEighthLine &&
                compiled_output.transcript == kEighthLine &&
                compiled_output.transcript.size() == 27U &&
                pair.compiled.main.pc == kTwentyThirdLink &&
                pair.compiled.main.next_pc == kTwentyThirdLink + 4U &&
                pair.compiled.main.read_gpr(2U) == 27U &&
                pair.compiled.main.retired_cycles == 165U,
            "eighth output was not serviced at its exact fixed policy");
    require_fifth_block_stack_state(pair.interpreted, 2U);
    require_fifth_block_stack_state(pair.compiled, 2U);
    pcosim::Protocol serviced;
    require(serviced
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 165U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "eighth-output interpreter checkpoint was not admitted");
    const auto comparison = serviced.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 165U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(comparison.equal(),
            "compiled eighth-output service diverged at " +
                comparison.field);
    const auto duplicate =
        pcorpus::service_cpu_branch_eighth_output(pair.compiled);
    require(duplicate.status ==
                pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced,
            "eighth output was serviced more than once");
  }
}

void exact_bgezall_ninth_output_and_completion_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair_after_eighth_output(pair, 4U);
    require(pair.compiled.main.pc == kTwentyFourthBgezall &&
                pair.compiled.main.read_gpr(2U) == 27U &&
                pair.compiled.main.read_gpr(8U) == 0U &&
                pair.compiled.main.read_gpr(10U) == kTwentyThirdLink &&
                pair.compiled.main.read_gpr(31U) == kTwentyThirdLink &&
                summary.compiled.compiled_exit.retired_instructions == 4U,
            "compiled BGEZALL entry lost its nonnegative source frontier");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_eighth_output(pair, 5U);
    require(pair.compiled.main.pc == kTwentyFourthDelay &&
                pair.compiled.main.next_pc == kTwentyFourthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc ==
                    kTwentyFourthBgezall &&
                pair.compiled.main.read_gpr(31U) == kTwentyFourthLink &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 5U,
            "compiled BGEZALL lost its taken link-before-delay frontier");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_eighth_output(pair, 6U);
    require(pair.compiled.main.pc == kTwentyFourthTarget &&
                pair.compiled.main.next_pc == kTwentyFourthTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == 2U &&
                summary.compiled.compiled_exit.retired_instructions == 6U,
            "compiled BGEZALL delay did not overwrite its unconditional link");
  }
  {
    PreparedPair pair;
    const auto summary = run_pair_after_eighth_output(pair, 13U);
    require(pair.compiled.main.pc == kTwentyFifthDelay &&
                pair.compiled.main.next_pc == kTwentyFifthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kTwentyFifthJal &&
                pair.compiled.main.read_gpr(4U) == kNinthOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kTwentyFifthLink &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled ninth-output JAL lost its exact delay frontier");
  }
  {
    PreparedPair pair;
    land_after_eighth_output(pair);
    auto* interpreted_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.interpreted);
    auto* compiled_boundary =
        pcorpus::cpu_branch_first_output_boundary(pair.compiled);
    require(interpreted_boundary != nullptr && compiled_boundary != nullptr,
            "ninth-output policy test lost its sealed boundary");
    const auto landed = run_pair_from_eighth_output(pair, 14U, true);
    require(landed.compiled.compiled_exit.retired_instructions == 8U &&
                pair.compiled.main.pc == kTwentyFifthTarget &&
                pair.compiled.main.next_pc == kTwentyFifthTarget + 4U &&
                pair.compiled.main.read_gpr(2U) == 0x08820000U &&
                pair.compiled.main.read_gpr(4U) == kNinthOutputArgument &&
                pair.compiled.main.read_gpr(5U) == 2U &&
                pair.compiled.main.read_gpr(31U) == kTwentyFifthLink &&
                pair.compiled.main.retired_cycles == 179U,
            "compiled BGEZALL route crossed or missed the ninth output");
    const auto premature =
        pcorpus::service_cpu_branch_ninth_output(pair.compiled);
    require(premature.status ==
                pcorpus::CpuBranchFirstOutputStatus::BoundaryNotObserved,
            "exact budget incorrectly minted a ninth-output receipt");
    const auto interpreted_observed = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{}, nullptr, interpreted_boundary);
    const auto compiled_observed = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{}, nullptr,
        compiled_boundary);
    require(interpreted_observed.reason ==
                    pcpu::StopReason::InstructionBoundary &&
                interpreted_observed.instructions == 0U &&
                compiled_observed.reason ==
                    pdispatch::CompiledDispatchStopReason::
                        InstructionBoundary &&
                compiled_observed.instructions == 0U &&
                compiled_observed.cycle == 179U,
            "landed ninth output was not observed without retirement");
    const auto interpreted_output =
        pcorpus::service_cpu_branch_ninth_output(pair.interpreted);
    const auto compiled_output =
        pcorpus::service_cpu_branch_ninth_output(pair.compiled);
    constexpr char kNinthLine[] =
        "bgezall: ra order: 00000002\n";
    require(interpreted_output.serviced() && compiled_output.serviced() &&
                interpreted_output.transcript == kNinthLine &&
                compiled_output.transcript == kNinthLine &&
                compiled_output.transcript.size() == 28U &&
                pair.compiled.main.pc == kTwentyFifthLink &&
                pair.compiled.main.next_pc == kTwentyFifthLink + 4U &&
                pair.compiled.main.read_gpr(2U) == 28U &&
                pair.compiled.main.retired_cycles == 179U,
            "ninth output was not serviced at its exact fixed policy");
    const auto duplicate =
        pcorpus::service_cpu_branch_ninth_output(pair.compiled);
    require(duplicate.status ==
                pcorpus::CpuBranchFirstOutputStatus::AlreadyServiced,
            "ninth output was serviced more than once");
  }
  {
    PreparedPair pair;
    land_after_ninth_output(pair);
    const auto return_frontier = run_pair_from_ninth_output(pair, 4U);
    require(pair.compiled.main.pc == kTwentySixthDelay &&
                pair.compiled.main.next_pc == kTwentySixthTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kTwentySixthJr &&
                pair.compiled.main.read_gpr(31U) == kTwentySixthTarget &&
                return_frontier.compiled.compiled_exit.retired_instructions ==
                    4U,
            "compiled final function return lost its shared delay frontier");
  }
  {
    PreparedPair pair;
    land_after_ninth_output(pair);
    const auto completed = run_pair_from_ninth_output(pair, 12U);
    require(completed.interpreted.cycle == 191U &&
                completed.compiled.cycle == 191U &&
                pair.compiled.main.pc == kSentinel &&
                pair.compiled.main.next_pc == kSentinel + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(0U) == 0U &&
                pair.compiled.main.read_gpr(2U) == 0U &&
                pair.compiled.main.read_gpr(29U) == kInitialStack &&
                pair.compiled.main.read_gpr(31U) == kSentinel &&
                completed.compiled.compiled_exit.retired_instructions == 7U,
            "compiled cpu_branch did not reach its exact cycle-191 sentinel");
  }
}

void exact_call_and_delay_frontiers_match() {
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 7U);
    require(pair.compiled.main.pc == kDelay &&
                pair.compiled.main.next_pc == kTarget &&
                pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == kJal &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(29U) == kStack &&
                pair.compiled.main.read_gpr(30U) == kStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                summary.compiled.compiled_exit.retired_instructions == 7U,
            "compiled cpu_branch lost its seven-retire JAL delay frontier");
    require_stack_state(pair.interpreted);
    require_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    const auto summary = run_pair(pair, 8U);
    require(pair.compiled.main.pc == kTarget &&
                pair.compiled.main.next_pc == kTarget + 4U &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                pair.compiled.main.read_gpr(29U) == kStack &&
                pair.compiled.main.read_gpr(30U) == kStack &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                summary.compiled.compiled_exit.retired_instructions == 8U,
            "compiled cpu_branch lost its eight-retire call target frontier");
    require_stack_state(pair.interpreted);
    require_stack_state(pair.compiled);
  }
}

void replace_live_jal_with_nop(
    pcorpus::PreparedCpuBranchFirstBlock& prepared) {
  pcpu::MemoryFault fault;
  require(prepared.memory->cpu_write(prepared.main, kJal, 0U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate, kJal, 4U,
                  fault) &&
              prepared.memory->cache_operation(
                  prepared.main, pmemory::CacheOperation::InstructionInvalidate,
                  kJal, 4U, fault),
          "could not expose the live cpu_branch JAL mutation");
}

void live_jal_content_mismatch_replays_exactly() {
  PreparedPair pair;
  replace_live_jal_with_nop(pair.interpreted);
  replace_live_jal_with_nop(pair.compiled);
  const auto summary = run_pair(pair, 7U);
  require(pair.compiled.main.pc == kDelay &&
              pair.compiled.main.next_pc == kLink &&
              !pair.compiled.main.in_delay_slot &&
              pair.compiled.main.delay_slot_owner_pc == 0U &&
              pair.compiled.main.read_gpr(31U) == kSentinel &&
              summary.compiled.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
              summary.compiled.compiled_exit.retired_instructions == 6U &&
              summary.compiled.compiled_exit.raw_word == 0U &&
              summary.compiled.compiled_exit.expected_word == 0x0e2010d0U,
          "live cpu_branch JAL mutation lost exact captured-fetch replay");
  require_stack_state(pair.interpreted);
  require_stack_state(pair.compiled);
}

void replace_second_delay_link_value(
    pcorpus::PreparedCpuBranchFirstBlock& prepared) {
  pcpu::MemoryFault fault;
  require(prepared.memory->cpu_write(prepared.main, kSecondDelay,
                                     0x241f0003U, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate,
                  kSecondDelay, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::InstructionInvalidate,
                  kSecondDelay, 4U, fault),
          "could not expose the live cpu_branch second-block delay mutation");
}

void live_second_delay_content_mismatch_replays_exactly() {
  PreparedPair pair;
  replace_second_delay_link_value(pair.interpreted);
  replace_second_delay_link_value(pair.compiled);
  const auto summary = run_pair(pair, 19U);
  require(pair.compiled.main.pc == kSecondTarget &&
              pair.compiled.main.next_pc == kSecondTarget + 4U &&
              !pair.compiled.main.in_delay_slot &&
              pair.compiled.main.delay_slot_owner_pc == 0U &&
              pair.compiled.main.read_gpr(31U) == 3U &&
              summary.compiled.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
              summary.compiled.compiled_exit.retired_instructions == 10U &&
              summary.compiled.compiled_exit.raw_word == 0x241f0003U &&
              summary.compiled.compiled_exit.expected_word == 0x241f0002U,
          "live cpu_branch second-block delay mutation lost captured-fetch replay");
  require_second_block_stack_state(pair.interpreted);
  require_second_block_stack_state(pair.compiled);
}

void replace_live_word(pcorpus::PreparedCpuBranchFirstBlock& prepared,
                       const std::uint32_t address,
                       const std::uint32_t word) {
  pcpu::MemoryFault fault;
  require(prepared.memory->cpu_write(prepared.main, address, word, 4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::DataWritebackInvalidate, address,
                  4U, fault) &&
              prepared.memory->cache_operation(
                  prepared.main,
                  pmemory::CacheOperation::InstructionInvalidate, address,
                  4U, fault),
          "could not expose a live cpu_branch mutation");
}

void live_second_lw_and_jal_mismatches_replay_exactly() {
  {
    PreparedPair pair;
    replace_live_word(pair.interpreted, kSecondLw, 0U);
    replace_live_word(pair.compiled, kSecondLw, 0U);
    const auto summary = run_pair(pair, 15U);
    require(pair.compiled.main.pc == kSecondLw + 4U &&
                pair.compiled.main.next_pc == kSecondLw + 8U &&
                pair.compiled.main.read_gpr(2U) == 0xffffffffU &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions == 6U &&
                summary.compiled.compiled_exit.raw_word == 0U &&
                summary.compiled.compiled_exit.expected_word == 0x8fc20000U,
            "live second-block LW mutation lost exact captured replay");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
  {
    PreparedPair pair;
    replace_live_word(pair.interpreted, kSecondJal, 0U);
    replace_live_word(pair.compiled, kSecondJal, 0U);
    const auto summary = run_pair(pair, 18U);
    require(pair.compiled.main.pc == kSecondDelay &&
                pair.compiled.main.next_pc == kSecondLink &&
                !pair.compiled.main.in_delay_slot &&
                pair.compiled.main.delay_slot_owner_pc == 0U &&
                pair.compiled.main.read_gpr(31U) == kLink &&
                summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions == 9U &&
                summary.compiled.compiled_exit.raw_word == 0U &&
                summary.compiled.compiled_exit.expected_word == 0x0e2010deU,
            "live second-block JAL mutation lost exact captured replay");
    require_second_block_stack_state(pair.interpreted);
    require_second_block_stack_state(pair.compiled);
  }
}

void live_third_block_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 4> kMutations{{
      {kThirdLui, 0U, 0x3c020882U, 23U, 3U},
      {kThirdAddiu, 0U, 0x2444bb20U, 24U, 4U},
      {kThirdJal, 0U, 0x0e20200aU, 26U, 6U},
      {kThirdDelay, 0x27dd0004U, 0x03c0e821U, 27U, 7U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary = run_pair(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live third-block mutation lost exact captured-fetch replay");
    if (mutation.address == kThirdLui) {
      require(pair.compiled.main.pc == kThirdAddiu &&
                  pair.compiled.main.next_pc == kThirdAddiu + 4U &&
                  pair.compiled.main.read_gpr(2U) == 2U,
              "mutated third-block LUI replay produced the wrong frontier");
    } else if (mutation.address == kThirdAddiu) {
      require(pair.compiled.main.pc == kThirdLw &&
                  pair.compiled.main.next_pc == kThirdLw + 4U &&
                  pair.compiled.main.read_gpr(4U) == 0U,
              "mutated third-block ADDIU replay produced the wrong frontier");
    } else if (mutation.address == kThirdJal) {
      require(pair.compiled.main.pc == kThirdDelay &&
                  pair.compiled.main.next_pc == kThirdLink &&
                  !pair.compiled.main.in_delay_slot &&
                  pair.compiled.main.delay_slot_owner_pc == 0U &&
                  pair.compiled.main.read_gpr(31U) == kLink,
              "mutated third-block JAL replay produced the wrong frontier");
    } else {
      require(pair.compiled.main.pc == kThirdTarget &&
                  pair.compiled.main.next_pc == kThirdTarget + 4U &&
                  !pair.compiled.main.in_delay_slot &&
                  pair.compiled.main.delay_slot_owner_pc == 0U &&
                  pair.compiled.main.read_gpr(31U) == kThirdLink &&
                  pair.compiled.main.read_gpr(29U) == kSecondStack + 4U,
              "mutated third-block delay replay produced the wrong frontier");
    }
    require_second_block_stack_state(pair.interpreted, 2U);
    require_second_block_stack_state(pair.compiled, 2U);
  }
}

void live_return_block_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 4> kMutations{{
      {kFourthEntry, 0U, 0x8fbf000cU, 1U, 0U},
      {kFourthEntry + 4U, 0U, 0x8fbe0008U, 2U, 1U},
      {kFourthJr, 0U, 0x03e00008U, 4U, 3U},
      {kFourthDelay, 0x27bdfff4U, 0x27bdfff0U, 5U, 4U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary =
        run_pair_after_first_output(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live return-block mutation lost exact captured-fetch replay");
  }
}

void live_jalr_path_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 15> kMutations{{
      {kFifthJal, 0U, 0x0e2010eaU, 6U, 0U},
      {kFifthDelay, 0x241f0003U, 0x00000000U, 7U, 1U},
      {kSixthLw, 0U, 0x8fc20000U, 14U, 6U},
      {kSixthLui, 0U, 0x3c080880U, 16U, 8U},
      {kSixthAddiu, 0x250843e8U, 0x250843e4U, 17U, 9U},
      {kSixthJalr, 0U, 0x0100f809U, 18U, 10U},
      {kSixthDelay, 0x241f0003U, 0x241f0002U, 19U, 11U},
      {kSeventhEntry, 0U, 0x03e01021U, 20U, 0U},
      {kSeventhEntry + 4U, 0U, 0x0140f821U, 21U, 1U},
      {kSeventhStore, 0U, 0xafc20000U, 22U, 2U},
      {kSeventhLui, 0U, 0x3c020882U, 23U, 3U},
      {kSeventhAddiu, 0x2444bb3cU, 0x2444bb38U, 24U, 4U},
      {kSeventhLw, 0x8fc50004U, 0x8fc50000U, 25U, 5U},
      {kSeventhJal, 0U, 0x0e20200aU, 26U, 6U},
      {kSeventhDelay, 0x2402fffeU, 0x2402ffffU, 27U, 7U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary =
        run_pair_after_first_output(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live test_jalr-path mutation lost captured-fetch replay");
  }
}

void live_nonra_path_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 15> kMutations{{
      {kEighthEntry, 0U, 0xafc20000U, 1U, 0U},
      {kEighthLw, 0x8fc20004U, 0x8fc20000U, 2U, 1U},
      {kEighthMove, 0U, 0x03e05021U, 3U, 2U},
      {kEighthLui, 0U, 0x3c090880U, 4U, 3U},
      {kEighthAddiu, 0x2529442cU, 0x25294428U, 5U, 4U},
      {kEighthJalr, 0U, 0x01201009U, 6U, 5U},
      {kEighthDelay, 0x24020001U, 0x00000000U, 7U, 6U},
      {kNinthEntry, 0x24020001U, 0x00000000U, 8U, 0U},
      {kNinthMove, 0U, 0x0140f821U, 9U, 1U},
      {kNinthStore, 0U, 0xafc20000U, 10U, 2U},
      {kNinthLui, 0U, 0x3c020882U, 11U, 3U},
      {kNinthAddiu, 0x2444bb54U, 0x2444bb50U, 12U, 4U},
      {kNinthLw, 0x8fc50004U, 0x8fc50000U, 13U, 5U},
      {kNinthJal, 0U, 0x0e20200aU, 14U, 6U},
      {kNinthDelay, 0x2402fffeU, 0x2402ffffU, 15U, 7U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary =
        run_pair_after_second_output(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live non-ra path mutation lost captured-fetch replay");
  }
}

void live_ordered_nonra_path_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 15> kMutations{{
      {kTenthEntry, 0U, 0xafc20000U, 1U, 0U},
      {kTenthLw, 0x8fc20004U, 0x8fc20000U, 2U, 1U},
      {kTenthMove, 0U, 0x03e05021U, 3U, 2U},
      {kTenthLui, 0U, 0x3c090880U, 4U, 3U},
      {kTenthAddiu, 0x25294470U, 0x2529446cU, 5U, 4U},
      {kTenthJalr, 0U, 0x01201009U, 6U, 5U},
      {kTenthDelay, 0x24020002U, 0x24020001U, 7U, 6U},
      {kEleventhEntry, 0x24020002U, 0x00000000U, 8U, 0U},
      {kEleventhMove, 0U, 0x0140f821U, 9U, 1U},
      {kEleventhStore, 0U, 0xafc20000U, 10U, 2U},
      {kEleventhLui, 0U, 0x3c020882U, 11U, 3U},
      {kEleventhAddiu, 0x2444bb68U, 0x2444bb64U, 12U, 4U},
      {kEleventhLw, 0x8fc50004U, 0x8fc50000U, 13U, 5U},
      {kEleventhJal, 0U, 0x0e20200aU, 14U, 6U},
      {kEleventhDelay, 0x2402fffeU, 0x2402ffffU, 15U, 7U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary =
        run_pair_after_third_output(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live ordered non-ra path mutation lost captured-fetch replay");
  }
}

void live_alias_path_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 15> kMutations{{
      {kTwelfthEntry, 0U, 0xafc20000U, 1U, 0U},
      {kTwelfthLw, 0x8fc20004U, 0x8fc20000U, 2U, 1U},
      {kTwelfthMove, 0U, 0x03e05021U, 3U, 2U},
      {kTwelfthLui, 0U, 0x3c080880U, 4U, 3U},
      {kTwelfthAddiu, 0x250844b8U, 0x250844b4U, 5U, 4U},
      {kTwelfthJalr, 0U, 0x01004009U, 6U, 5U},
      {kTwelfthDelay, 0x24080003U, 0x00000000U, 7U, 6U},
      {kThirteenthEntry, 0x24020003U, 0x24020002U, 8U, 0U},
      {kThirteenthMove, 0U, 0x0140f821U, 9U, 1U},
      {kThirteenthStore, 0U, 0xafc20000U, 10U, 2U},
      {kThirteenthLui, 0U, 0x3c020882U, 11U, 3U},
      {kThirteenthAddiu, 0x2444bb84U, 0x2444bb80U, 12U, 4U},
      {kThirteenthLw, 0x8fc50004U, 0x8fc50000U, 13U, 5U},
      {kThirteenthJal, 0U, 0x0e20200aU, 14U, 6U},
      {kThirteenthDelay, 0x27bd0004U, 0x03c0e821U, 15U, 7U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary =
        run_pair_after_fourth_output(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live rs/rd-alias path mutation lost captured-fetch replay");
  }
}

void live_bltzal_path_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 25> kMutations{{
      {kFourteenthEntry, 0U, 0x8fbf000cU, 1U, 0U},
      {kFourteenthLoadFp, 0U, 0x8fbe0008U, 2U, 1U},
      {kFourteenthRestoreSp, 0U, 0x27bd0010U, 3U, 2U},
      {kFourteenthJr, 0U, 0x03e00008U, 4U, 3U},
      {kFourteenthDelay, 0x27bdfff4U, 0x27bdfff0U, 5U, 4U},
      {kFifteenthEntry, 0U, 0x0e201139U, 6U, 0U},
      {kFifteenthDelay, 0x24020003U, 0x00000000U, 7U, 1U},
      {kSixteenthStoreRa, 0U, 0xafbf000cU, 9U, 1U},
      {kSixteenthStoreFp, 0U, 0xafbe0008U, 10U, 2U},
      {kSixteenthMoveFp, 0U, 0x03a0f021U, 11U, 3U},
      {kSixteenthLiV0, 0x2402fffeU, 0x2402ffffU, 12U, 4U},
      {kSixteenthStore, 0U, 0xafc20000U, 13U, 5U},
      {kSixteenthLw, 0x8fc20004U, 0x8fc20000U, 14U, 6U},
      {kSixteenthMove, 0U, 0x03e05021U, 15U, 7U},
      {kSixteenthLiT0, 0x24080000U, 0x2408ffffU, 16U, 8U},
      {kSixteenthBltzal, 0U, 0x05100004U, 17U, 9U},
      {kSixteenthDelay, 0x241f0003U, 0x241f0002U, 18U, 10U},
      {kSeventeenthEntry, 0U, 0x03e01021U, 19U, 0U},
      {kSeventeenthMove, 0U, 0x0140f821U, 20U, 1U},
      {kSeventeenthStore, 0U, 0xafc20000U, 21U, 2U},
      {kSeventeenthLui, 0U, 0x3c020882U, 22U, 3U},
      {kSeventeenthAddiu, 0x2444bba0U, 0x2444bb9cU, 23U, 4U},
      {kSeventeenthLw, 0x8fc50004U, 0x8fc50000U, 24U, 5U},
      {kSeventeenthJal, 0U, 0x0e20200aU, 25U, 6U},
      {kSeventeenthDelay, 0x2402fffeU, 0x2402ffffU, 26U, 7U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary =
        run_pair_after_fifth_output(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live BLTZAL path mutation lost captured-fetch replay");
  }

  {
    PreparedPair pair;
    const auto staged = run_pair_after_fifth_output(pair, 7U);
    require(staged.compiled.implementation_id ==
                    kFifteenthImplementationId &&
                pair.compiled.main.pc == kSixteenthEntry &&
                !pair.compiled.main.in_delay_slot,
            "shared BLTZAL-entry mutation was not staged after its JR use");
    constexpr std::uint32_t kReplacement = 0x27bdfff4U;
    replace_live_word(pair.interpreted, kSixteenthEntry, kReplacement);
    replace_live_word(pair.compiled, kSixteenthEntry, kReplacement);
    const auto interpreted = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted.instructions == 1U && compiled.instructions == 1U &&
                compiled.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled.implementation_id == kSixteenthImplementationId &&
                compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                compiled.compiled_exit.retired_instructions == 0U &&
                compiled.compiled_exit.raw_word == kReplacement &&
                compiled.compiled_exit.expected_word == 0x27bdfff0U,
            "staged shared BLTZAL-entry mutation lost its distinct guard");
    pcosim::Protocol protocol;
    require(protocol
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 107U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "staged shared-entry interpreter checkpoint was not admitted");
    const auto comparison = protocol.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 107U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(comparison.equal(),
            "staged shared-entry replay diverged at " + comparison.field);
  }
}

void live_bltzall_path_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 14> kMutations{{
      {kEighteenthEntry, 0U, 0xafc20000U, 1U, 0U},
      {kEighteenthLw, 0x8fc20004U, 0x8fc20000U, 2U, 1U},
      {kEighteenthMove, 0U, 0x03e05021U, 3U, 2U},
      {kEighteenthLiT0, 0x24080000U, 0x2408ffffU, 4U, 3U},
      {kEighteenthBltzall, 0U, 0x05120004U, 5U, 4U},
      {kEighteenthDelay, 0x241f0003U, 0x241f0002U, 6U, 5U},
      {kNineteenthEntry, 0U, 0x03e01021U, 7U, 0U},
      {kNineteenthMove, 0U, 0x0140f821U, 8U, 1U},
      {kNineteenthStore, 0U, 0xafc20000U, 9U, 2U},
      {kNineteenthLui, 0U, 0x3c020882U, 10U, 3U},
      {kNineteenthAddiu, 0x2444bbb8U, 0x2444bbb4U, 11U, 4U},
      {kNineteenthLw, 0x8fc50004U, 0x8fc50000U, 12U, 5U},
      {kNineteenthJal, 0U, 0x0e20200aU, 13U, 6U},
      {kNineteenthDelay, 0x27bd0004U, 0x03c0e821U, 14U, 7U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary =
        run_pair_after_sixth_output(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live BLTZALL path mutation lost captured-fetch replay");
  }
}

void live_bgezal_path_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 25> kMutations{{
      {kTwentiethEntry, 0U, 0x8fbf000cU, 1U, 0U},
      {kTwentiethLoadFp, 0U, 0x8fbe0008U, 2U, 1U},
      {kTwentiethRestoreSp, 0x27bd0014U, 0x27bd0010U, 3U, 2U},
      {kTwentiethJr, 0U, 0x03e00008U, 4U, 3U},
      {kTwentiethDelay, 0x27bdfff4U, 0x27bdfff0U, 5U, 4U},
      {kTwentyFirstEntry, 0U, 0x0e201164U, 6U, 0U},
      {kTwentyFirstDelay, 0x24020001U, 0x00000000U, 7U, 1U},
      {kTwentySecondStoreRa, 0U, 0xafbf000cU, 9U, 1U},
      {kTwentySecondStoreFp, 0U, 0xafbe0008U, 10U, 2U},
      {kTwentySecondMoveFp, 0U, 0x03a0f021U, 11U, 3U},
      {kTwentySecondLiV0, 0x2402fffeU, 0x2402ffffU, 12U, 4U},
      {kTwentySecondStore, 0U, 0xafc20000U, 13U, 5U},
      {kTwentySecondLw, 0x8fc20004U, 0x8fc20000U, 14U, 6U},
      {kTwentySecondMove, 0U, 0x03e05021U, 15U, 7U},
      {kTwentySecondLiT0, 0x2408ffffU, 0x24080000U, 16U, 8U},
      {kTwentySecondBgezal, 0U, 0x05110004U, 17U, 9U},
      {kTwentySecondDelay, 0x241f0003U, 0x241f0002U, 18U, 10U},
      {kTwentyThirdEntry, 0U, 0x03e01021U, 19U, 0U},
      {kTwentyThirdMove, 0U, 0x0140f821U, 20U, 1U},
      {kTwentyThirdStore, 0U, 0xafc20000U, 21U, 2U},
      {kTwentyThirdLui, 0U, 0x3c020882U, 22U, 3U},
      {kTwentyThirdAddiu, 0x2444bbd4U, 0x2444bbd0U, 23U, 4U},
      {kTwentyThirdLw, 0x8fc50004U, 0x8fc50000U, 24U, 5U},
      {kTwentyThirdJal, 0U, 0x0e20200aU, 25U, 6U},
      {kTwentyThirdDelay, 0x2402fffeU, 0x2402ffffU, 26U, 7U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary =
        run_pair_after_seventh_output(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live BGEZAL path mutation lost captured-fetch replay");
  }

  {
    PreparedPair pair;
    const auto staged = run_pair_after_seventh_output(pair, 7U);
    require(staged.compiled.implementation_id ==
                    kTwentyFirstImplementationId &&
                pair.compiled.main.pc == kTwentySecondEntry &&
                !pair.compiled.main.in_delay_slot,
            "shared BGEZAL-entry mutation was not staged after its JR use");
    constexpr std::uint32_t kReplacement = 0x27bdfff4U;
    replace_live_word(pair.interpreted, kTwentySecondEntry, kReplacement);
    replace_live_word(pair.compiled, kTwentySecondEntry, kReplacement);
    const auto interpreted = pair.interpreted_scheduler.run(
        pair.interpreted.main, pair.interpreted.media_engine,
        *pair.interpreted.memory, pcpu::Interpreter{}, 1U,
        pcpu::InstructionTiming{});
    const auto compiled = pair.dispatcher.run(
        pair.compiled.main, pair.compiled.media_engine,
        *pair.compiled.memory, pcpu::Interpreter{},
        pair.compiled_scheduler, 1U, pcpu::InstructionTiming{});
    require(interpreted.instructions == 1U && compiled.instructions == 1U &&
                compiled.selection_status ==
                    pdispatch::CompiledSelectionStatus::Found &&
                compiled.implementation_id ==
                    kTwentySecondImplementationId &&
                compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                compiled.compiled_exit.retired_instructions == 0U &&
                compiled.compiled_exit.raw_word == kReplacement &&
                compiled.compiled_exit.expected_word == 0x27bdfff0U,
            "staged shared BGEZAL-entry mutation lost its distinct guard");
    pcosim::Protocol protocol;
    require(protocol
                .submit(pcosim::Engine::Interpreter,
                        pcosim::make_checkpoint(
                            0U, 147U, pair.interpreted.main,
                            pair.interpreted.media_engine,
                            *pair.interpreted.memory))
                .waiting(),
            "staged BGEZAL-entry interpreter checkpoint was not admitted");
    const auto comparison = protocol.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 147U, pair.compiled.main,
                                pair.compiled.media_engine,
                                *pair.compiled.memory));
    require(comparison.equal(),
            "staged BGEZAL-entry replay diverged at " +
                comparison.field);
  }
}

void live_bgezall_path_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 14> kMutations{{
      {kTwentyFourthStore, 0U, 0xafc20000U, 1U, 0U},
      {kTwentyFourthLw, 0x8fc20004U, 0x8fc20000U, 2U, 1U},
      {kTwentyFourthMove, 0U, 0x03e05021U, 3U, 2U},
      {kTwentyFourthLiT0, 0x2408ffffU, 0x24080000U, 4U, 3U},
      {kTwentyFourthBgezall, 0U, 0x05130004U, 5U, 4U},
      {kTwentyFourthDelay, 0x241f0003U, 0x241f0002U, 6U, 5U},
      {kTwentyFifthEntry, 0U, 0x03e01021U, 7U, 0U},
      {kTwentyFifthMove, 0U, 0x0140f821U, 8U, 1U},
      {kTwentyFifthStore, 0U, 0xafc20000U, 9U, 2U},
      {kTwentyFifthLui, 0U, 0x3c020882U, 10U, 3U},
      {kTwentyFifthAddiu, 0x2444bbecU, 0x2444bbe8U, 11U, 4U},
      {kTwentyFifthLw, 0x8fc50004U, 0x8fc50000U, 12U, 5U},
      {kTwentyFifthJal, 0U, 0x0e20200aU, 13U, 6U},
      {kTwentyFifthDelay, 0x27bd0004U, 0x03c0e821U, 14U, 7U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary =
        run_pair_after_eighth_output(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live BGEZALL path mutation lost captured-fetch replay");
  }
}

void live_final_return_mismatches_replay_exactly() {
  struct Mutation final {
    std::uint32_t address;
    std::uint32_t replacement_word;
    std::uint32_t expected_word;
    std::size_t budget;
    std::uint32_t retired;
  };
  constexpr std::array<Mutation, 12> kMutations{{
      {kTwentySixthLoadRa, 0U, 0x8fbf000cU, 1U, 0U},
      {kTwentySixthLoadFp, 0U, 0x8fbe0008U, 2U, 1U},
      {kTwentySixthRestoreSp, 0x27bd0014U, 0x27bd0010U, 3U, 2U},
      {kTwentySixthJr, 0U, 0x03e00008U, 4U, 3U},
      {kTwentySixthDelay, 0x27bdfff4U, 0x27bdfff0U, 5U, 4U},
      {kTwentySeventhMoveV0, 0x24020001U, 0x00001021U, 6U, 0U},
      {kTwentySeventhMoveSp, 0U, 0x03c0e821U, 7U, 1U},
      {kTwentySeventhLoadRa, 0U, 0x8fbf000cU, 8U, 2U},
      {kTwentySeventhLoadFp, 0U, 0x8fbe0008U, 9U, 3U},
      {kTwentySeventhRestoreSp, 0x27bd0014U, 0x27bd0010U, 10U, 4U},
      {kTwentySeventhJr, 0U, 0x03e00008U, 11U, 5U},
      {kTwentySeventhDelay, 0x24020001U, 0x00000000U, 12U, 6U},
  }};
  for (const auto& mutation : kMutations) {
    PreparedPair pair;
    land_after_ninth_output(pair);
    replace_live_word(pair.interpreted, mutation.address,
                      mutation.replacement_word);
    replace_live_word(pair.compiled, mutation.address,
                      mutation.replacement_word);
    const auto summary =
        run_pair_from_ninth_output(pair, mutation.budget);
    require(summary.compiled.compiled_exit.reason ==
                    PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                summary.compiled.compiled_exit.retired_instructions ==
                    mutation.retired &&
                summary.compiled.compiled_exit.raw_word ==
                    mutation.replacement_word &&
                summary.compiled.compiled_exit.expected_word ==
                    mutation.expected_word,
            "live final-return mutation lost captured-fetch replay");
  }
}

void synthetic_bltzall_taken_and_annul_match() {
  const auto run = [](const std::uint32_t input,
                      const std::uint32_t delay_word,
                      const std::uint32_t expected_reason,
                      const std::uint32_t expected_retired,
                      const std::uint32_t expected_pc,
                      const std::uint32_t expected_v0) {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    replace_live_word(prepared, kSyntheticBltzallEntry, 0x05120004U);
    replace_live_word(prepared, kSyntheticBltzallDelay, delay_word);
    prepared.main.pc = kSyntheticBltzallEntry;
    prepared.main.next_pc = kSyntheticBltzallDelay;
    prepared.main.in_delay_slot = false;
    prepared.main.delay_slot_owner_pc = 0U;
    prepared.main.write_gpr(2U, 0x55555555U);
    prepared.main.write_gpr(8U, input);
    prepared.main.write_gpr(31U, 0xaaaaaaaaU);
    PspCompiledExitV1 output{};
    int generated_result = 0;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 2U);
      generated_result =
          psprecomp_generated_cpu_branch_synthetic_bltzall(
              &runtime, &output);
      const bool expected_generated_result =
          expected_reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE
              ? generated_result != 0
              : generated_result == 0;
      const bool expected_quiescence =
          expected_reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE
              ? runtime.quiescent_for_handoff()
              : !runtime.quiescent_for_handoff();
      require(expected_generated_result &&
                  output.reason == expected_reason &&
                  output.retired_instructions == expected_retired &&
                  expected_quiescence,
              "synthetic BLTZALL returned the wrong terminal state: input=" +
                  std::to_string(input) +
                  " delay=" + std::to_string(delay_word) +
                  " expected_reason=" + std::to_string(expected_reason) +
                  " actual_reason=" + std::to_string(output.reason) +
                  " expected_retired=" +
                  std::to_string(expected_retired) +
                  " actual_retired=" +
                  std::to_string(output.retired_instructions) +
                  " generated_result=" +
                  std::to_string(generated_result));
    }
    const bool expected_frontier =
        expected_reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH
            ? prepared.main.pc == kSyntheticBltzallDelay &&
                  prepared.main.next_pc == kSyntheticBltzallTaken &&
                  prepared.main.in_delay_slot &&
                  prepared.main.delay_slot_owner_pc ==
                      kSyntheticBltzallEntry &&
                  output.address == kSyntheticBltzallDelay &&
                  output.raw_word == delay_word &&
                  output.expected_word == 0x24020007U
            : prepared.main.pc == expected_pc &&
                  prepared.main.next_pc == expected_pc + 4U &&
                  !prepared.main.in_delay_slot &&
                  prepared.main.delay_slot_owner_pc == 0U;
    require(expected_frontier &&
                prepared.main.read_gpr(2U) == expected_v0 &&
                prepared.main.read_gpr(31U) == kSyntheticBltzallLink,
            "synthetic BLTZALL lost its sign, annul, or link semantics");
  };

  run(0xffffffffU, 0x24020007U,
      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE, 2U,
      kSyntheticBltzallTaken, 7U);
  run(0U, 0x24020007U, PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE, 1U,
      kSyntheticBltzallFallthrough, 0x55555555U);
  run(0U, 0x24020008U, PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE, 1U,
      kSyntheticBltzallFallthrough, 0x55555555U);
  run(0xffffffffU, 0x24020008U,
      PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH, 1U,
      kSyntheticBltzallDelay, 0x55555555U);
}

void synthetic_bgezal_sign_alias_and_delay_match() {
  for (const auto input :
       {UINT32_C(0xffffffff), UINT32_C(0x00000000)}) {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    replace_live_word(prepared, kSyntheticBgezalEntry, 0x07f10004U);
    replace_live_word(prepared, kSyntheticBgezalDelay, 0x24020007U);
    prepared.main.pc = kSyntheticBgezalEntry;
    prepared.main.next_pc = kSyntheticBgezalDelay;
    prepared.main.in_delay_slot = false;
    prepared.main.delay_slot_owner_pc = 0U;
    prepared.main.write_gpr(2U, 0x55555555U);
    prepared.main.write_gpr(31U, input);
    PspCompiledExitV1 output{};
    int generated_result = 0;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 2U);
      generated_result =
          psprecomp_generated_cpu_branch_synthetic_bgezal(
              &runtime, &output);
      require(generated_result != 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  output.retired_instructions == 2U &&
                  runtime.quiescent_for_handoff(),
              "synthetic BGEZAL did not retire its branch and delay");
    }
    const auto expected_target =
        input == 0U ? kSyntheticBgezalTaken
                    : kSyntheticBgezalFallthrough;
    require(prepared.main.pc == expected_target &&
                prepared.main.next_pc == expected_target + 4U &&
                !prepared.main.in_delay_slot &&
                prepared.main.delay_slot_owner_pc == 0U &&
                prepared.main.read_gpr(2U) == 7U &&
                prepared.main.read_gpr(31U) == kSyntheticBgezalLink,
            "synthetic BGEZAL lost sign, source-before-link, or delay "
            "semantics");
  }

  for (const auto delay_word :
       {UINT32_C(0x24020007), UINT32_C(0x24020008)}) {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    replace_live_word(prepared, kSyntheticBgezalEntry, 0x07f10004U);
    replace_live_word(prepared, kSyntheticBgezalDelay, delay_word);
    prepared.main.pc = kSyntheticBgezalEntry;
    prepared.main.next_pc = kSyntheticBgezalDelay;
    prepared.main.in_delay_slot = false;
    prepared.main.delay_slot_owner_pc = 0U;
    prepared.main.write_gpr(2U, 0x55555555U);
    prepared.main.write_gpr(31U, 0xffffffffU);
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 1U);
      generated_result =
          psprecomp_generated_cpu_branch_synthetic_bgezal(
              &runtime, &output);
      require(generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
                  output.retired_instructions == 1U &&
                  prepared.main.pc == kSyntheticBgezalDelay &&
                  prepared.main.next_pc ==
                      kSyntheticBgezalFallthrough &&
                  prepared.main.in_delay_slot &&
                  prepared.main.delay_slot_owner_pc ==
                      kSyntheticBgezalEntry &&
                  prepared.main.read_gpr(31U) ==
                      kSyntheticBgezalLink &&
                  prepared.main.read_gpr(2U) == 0x55555555U &&
                  runtime.quiescent_for_handoff(),
              "synthetic BGEZAL budget frontier lost its non-likely delay: "
              "delay=" +
                  std::to_string(delay_word) +
                  " result=" + std::to_string(generated_result) +
                  " reason=" + std::to_string(output.reason) +
                  " retired=" +
                  std::to_string(output.retired_instructions) +
                  " pc=" + std::to_string(prepared.main.pc) +
                  " next_pc=" + std::to_string(prepared.main.next_pc) +
                  " in_delay=" +
                  std::to_string(prepared.main.in_delay_slot ? 1U : 0U) +
                  " owner=" +
                  std::to_string(prepared.main.delay_slot_owner_pc) +
                  " ra=" +
                  std::to_string(prepared.main.read_gpr(31U)) +
                  " v0=" +
                  std::to_string(prepared.main.read_gpr(2U)) +
                  " quiescent=" +
                  std::to_string(runtime.quiescent_for_handoff() ? 1U : 0U));
    }
  }

  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    replace_live_word(prepared, kSyntheticBgezalEntry, 0x07f10004U);
    replace_live_word(prepared, kSyntheticBgezalDelay, 0x24020008U);
    prepared.main.pc = kSyntheticBgezalEntry;
    prepared.main.next_pc = kSyntheticBgezalDelay;
    prepared.main.in_delay_slot = false;
    prepared.main.delay_slot_owner_pc = 0U;
    prepared.main.write_gpr(2U, 0x55555555U);
    prepared.main.write_gpr(31U, 0xffffffffU);
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 2U);
      generated_result =
          psprecomp_generated_cpu_branch_synthetic_bgezal(
              &runtime, &output);
      require(generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
                  output.retired_instructions == 1U &&
                  output.address == kSyntheticBgezalDelay &&
                  output.raw_word == 0x24020008U &&
                  output.expected_word == 0x24020007U &&
                  prepared.main.pc == kSyntheticBgezalDelay &&
                  prepared.main.next_pc ==
                      kSyntheticBgezalFallthrough &&
                  prepared.main.in_delay_slot &&
                  prepared.main.delay_slot_owner_pc ==
                      kSyntheticBgezalEntry &&
                  !runtime.quiescent_for_handoff(),
              "synthetic BGEZAL untaken delay mismatch was not precise");
    }
  }
}

void synthetic_bgezall_sign_alias_annul_and_delay_match() {
  const auto run = [](const std::uint32_t input,
                      const std::uint32_t delay_word,
                      const std::uint32_t expected_reason,
                      const std::uint32_t expected_retired,
                      const std::uint32_t expected_pc,
                      const std::uint32_t expected_v0) {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    replace_live_word(prepared, kSyntheticBgezallEntry, 0x07f30004U);
    replace_live_word(prepared, kSyntheticBgezallDelay, delay_word);
    prepared.main.pc = kSyntheticBgezallEntry;
    prepared.main.next_pc = kSyntheticBgezallDelay;
    prepared.main.in_delay_slot = false;
    prepared.main.delay_slot_owner_pc = 0U;
    prepared.main.write_gpr(2U, 0x55555555U);
    prepared.main.write_gpr(31U, input);
    PspCompiledExitV1 output{};
    int generated_result = 0;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 2U);
      generated_result =
          psprecomp_generated_cpu_branch_synthetic_bgezall(
              &runtime, &output);
      const bool expected_generated_result =
          expected_reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE
              ? generated_result != 0
              : generated_result == 0;
      const bool expected_quiescence =
          expected_reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE
              ? runtime.quiescent_for_handoff()
              : !runtime.quiescent_for_handoff();
      require(expected_generated_result &&
                  output.reason == expected_reason &&
                  output.retired_instructions == expected_retired &&
                  expected_quiescence,
              "synthetic BGEZALL returned the wrong terminal state");
    }
    const bool expected_frontier =
        expected_reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH
            ? prepared.main.pc == kSyntheticBgezallDelay &&
                  prepared.main.next_pc == kSyntheticBgezallTaken &&
                  prepared.main.in_delay_slot &&
                  prepared.main.delay_slot_owner_pc ==
                      kSyntheticBgezallEntry &&
                  output.address == kSyntheticBgezallDelay &&
                  output.raw_word == delay_word &&
                  output.expected_word == 0x24020007U
            : prepared.main.pc == expected_pc &&
                  prepared.main.next_pc == expected_pc + 4U &&
                  !prepared.main.in_delay_slot &&
                  prepared.main.delay_slot_owner_pc == 0U;
    require(expected_frontier &&
                prepared.main.read_gpr(2U) == expected_v0 &&
                prepared.main.read_gpr(31U) == kSyntheticBgezallLink,
            "synthetic BGEZALL lost source-before-link, annul, or delay "
            "semantics");
  };

  run(0U, 0x24020007U, PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE, 2U,
      kSyntheticBgezallTaken, 7U);
  run(0xffffffffU, 0x24020007U,
      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE, 1U,
      kSyntheticBgezallFallthrough, 0x55555555U);
  run(0xffffffffU, 0x24020008U,
      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE, 1U,
      kSyntheticBgezallFallthrough, 0x55555555U);
  run(0U, 0x24020008U, PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH, 1U,
      kSyntheticBgezallDelay, 0x55555555U);
}

void synthetic_bltzal_sign_and_unconditional_link_match() {
  for (const auto input :
       {UINT32_C(0xffffffff), UINT32_C(0x00000000)}) {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    replace_live_word(prepared, kSyntheticBltzalEntry, 0x05100004U);
    replace_live_word(prepared, kSyntheticBltzalDelay, 0x24020007U);
    prepared.main.pc = kSyntheticBltzalEntry;
    prepared.main.next_pc = kSyntheticBltzalDelay;
    prepared.main.in_delay_slot = false;
    prepared.main.delay_slot_owner_pc = 0U;
    prepared.main.write_gpr(8U, input);
    prepared.main.write_gpr(31U, 0xaaaaaaaaU);
    PspCompiledExitV1 output{};
    int generated_result = 0;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 2U);
      generated_result =
          psprecomp_generated_cpu_branch_synthetic_bltzal(&runtime, &output);
      require(generated_result != 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  output.retired_instructions == 2U &&
                  runtime.quiescent_for_handoff(),
              "synthetic BLTZAL did not retire its branch and delay");
    }
    const auto expected_target =
        input == 0xffffffffU ? kSyntheticBltzalTaken
                             : kSyntheticBltzalFallthrough;
    require(prepared.main.pc == expected_target &&
                prepared.main.next_pc == expected_target + 4U &&
                !prepared.main.in_delay_slot &&
                prepared.main.read_gpr(2U) == 7U &&
                prepared.main.read_gpr(31U) == kSyntheticBltzalLink,
            "synthetic BLTZAL lost sign selection or unconditional link");
  }
}

void distinct_store_sources_match() {
  constexpr std::uint32_t kA0 = 0x11112222U;
  constexpr std::uint32_t kA1 = 0x33334444U;
  constexpr std::uint32_t kOldFramePointer = 0x55556666U;
  constexpr std::array<std::uint32_t, 4> kExpected{{
      kA0, kA1, kOldFramePointer, kSentinel,
  }};
  PreparedPair pair;
  for (auto* prepared : {&pair.interpreted, &pair.compiled}) {
    prepared->main.write_gpr(4U, kA0);
    prepared->main.write_gpr(5U, kA1);
    prepared->main.write_gpr(30U, kOldFramePointer);
  }
  static_cast<void>(run_pair(pair, 8U));
  require_stack_state(pair.interpreted, kExpected);
  require_stack_state(pair.compiled, kExpected);
}

void direct_invocation_and_provenance_rejection() {
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    PspCompiledExitV1 output{};
    int generated_result = 0;
    PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                               pcpu::InstructionTiming{}, 9U);
    const auto status = psprecomp_generated_cpu_branch_invoke(
        kImplementationId, &runtime, &output, &generated_result);
    require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                generated_result != 0 &&
                output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                output.retired_instructions == 8U &&
                prepared.main.retired_cycles == 8U &&
                prepared.main.pc == kTarget && runtime.quiescent_for_handoff(),
            "budget-nine direct cpu_branch invocation did not stop at block end");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    prepared.main.provenance.edge = "stale edge";
    const auto state_before = prepared.main;
    const auto memory_before = prepared.memory->cosim_checkpoint();
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kImplementationId, &runtime, &output, &generated_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH &&
                  output.retired_instructions == 0U,
              "stale cpu_branch provenance reached generated instructions");
    }
    require(pcpu::same_cpu_state(prepared.main, state_before) &&
                prepared.memory->cosim_checkpoint() == memory_before,
            "rejected cpu_branch provenance changed CPU or memory state");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    PspCompiledExitV1 first_output{};
    PspCompiledExitV1 second_output{};
    PspCompiledExitV1 third_output{};
    PspCompiledExitV1 fourth_output{};
    PspCompiledExitV1 fifth_output{};
    PspCompiledExitV1 sixth_output{};
    PspCompiledExitV1 seventh_output{};
    PspCompiledExitV1 eighth_output{};
    PspCompiledExitV1 ninth_output{};
    PspCompiledExitV1 tenth_output{};
    PspCompiledExitV1 eleventh_output{};
    PspCompiledExitV1 twelfth_output{};
    PspCompiledExitV1 thirteenth_output{};
    PspCompiledExitV1 fourteenth_output{};
    PspCompiledExitV1 fifteenth_output{};
    PspCompiledExitV1 sixteenth_output{};
    PspCompiledExitV1 seventeenth_output{};
    PspCompiledExitV1 eighteenth_output{};
    PspCompiledExitV1 nineteenth_output{};
    PspCompiledExitV1 twentieth_output{};
    PspCompiledExitV1 twenty_first_output{};
    PspCompiledExitV1 twenty_second_output{};
    PspCompiledExitV1 twenty_third_output{};
    PspCompiledExitV1 twenty_fourth_output{};
    PspCompiledExitV1 twenty_fifth_output{};
    PspCompiledExitV1 twenty_sixth_output{};
    PspCompiledExitV1 twenty_seventh_output{};
    int first_result = 0;
    int second_result = 0;
    int third_result = 0;
    int fourth_result = 0;
    int fifth_result = 0;
    int sixth_result = 0;
    int seventh_result = 0;
    int eighth_result = 0;
    int ninth_result = 0;
    int tenth_result = 0;
    int eleventh_result = 0;
    int twelfth_result = 0;
    int thirteenth_result = 0;
    int fourteenth_result = 0;
    int fifteenth_result = 0;
    int sixteenth_result = 0;
    int seventeenth_result = 0;
    int eighteenth_result = 0;
    int nineteenth_result = 0;
    int twentieth_result = 0;
    int twenty_first_result = 0;
    int twenty_second_result = 0;
    int twenty_third_result = 0;
    int twenty_fourth_result = 0;
    int twenty_fifth_result = 0;
    int twenty_sixth_result = 0;
    int twenty_seventh_result = 0;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 12U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kImplementationId, &runtime, &first_output, &first_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  first_result != 0 &&
                  first_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  first_output.retired_instructions == 8U &&
                  runtime.quiescent_for_handoff(),
              "direct cpu_branch first block did not hand off to test_jal");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 12U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kSecondImplementationId, &runtime, &second_output, &second_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  second_result != 0 &&
                  second_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  second_output.retired_instructions == 11U &&
                  prepared.main.retired_cycles == 19U &&
                  prepared.main.pc == kSecondTarget &&
                  prepared.main.next_pc == kSecondTarget + 4U &&
                  prepared.main.read_gpr(31U) == 2U &&
                  runtime.quiescent_for_handoff(),
              "direct cpu_branch second block did not stop after eleven retires");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 9U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kThirdImplementationId, &runtime, &third_output, &third_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  third_result != 0 &&
                  third_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  third_output.retired_instructions == 8U &&
                  prepared.main.retired_cycles == 27U &&
                  prepared.main.pc == kThirdTarget &&
                  prepared.main.next_pc == kThirdTarget + 4U &&
                  prepared.main.read_gpr(4U) == kOutputArgument &&
                  prepared.main.read_gpr(5U) == 2U &&
                  prepared.main.read_gpr(31U) == kThirdLink &&
                  runtime.quiescent_for_handoff(),
              "direct cpu_branch third block crossed the output boundary");
    }
    {
      auto* boundary =
          pcorpus::cpu_branch_first_output_boundary(prepared);
      require(boundary != nullptr,
              "direct return setup lost its first output boundary");
      pcpu::CooperativeScheduler scheduler;
      const auto observed = scheduler.run(
          prepared.main, prepared.media_engine, *prepared.memory,
          pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
          boundary);
      const auto serviced =
          pcorpus::service_cpu_branch_first_output(prepared);
      require(observed.reason == pcpu::StopReason::InstructionBoundary &&
                  observed.instructions == 0U && serviced.serviced(),
              "direct return setup did not obtain an output receipt");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 5U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kFourthImplementationId, &runtime, &fourth_output, &fourth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  fourth_result != 0 &&
                  fourth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  fourth_output.retired_instructions == 5U &&
                  prepared.main.retired_cycles == 32U &&
                  prepared.main.pc == kFourthTarget &&
                  prepared.main.next_pc == kFourthTarget + 4U &&
                  prepared.main.read_gpr(29U) == kSecondStack &&
                  prepared.main.read_gpr(30U) == kStack &&
                  runtime.quiescent_for_handoff(),
              "direct cpu_branch return did not stop after five retires");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 2U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kFifthImplementationId, &runtime, &fifth_output, &fifth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  fifth_result != 0 &&
                  fifth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  fifth_output.retired_instructions == 2U &&
                  prepared.main.retired_cycles == 34U &&
                  prepared.main.pc == kSixthEntry &&
                  prepared.main.read_gpr(31U) == kFifthLink &&
                  runtime.quiescent_for_handoff(),
              "direct test_jalr caller did not reach the callee");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 12U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kSixthImplementationId, &runtime, &sixth_output, &sixth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  sixth_result != 0 &&
                  sixth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  sixth_output.retired_instructions == 12U &&
                  prepared.main.retired_cycles == 46U &&
                  prepared.main.pc == kSixthTarget &&
                  prepared.main.read_gpr(31U) == 2U &&
                  prepared.main.read_gpr(10U) == kFifthLink &&
                  runtime.quiescent_for_handoff(),
              "direct test_jalr entry did not reach its target");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kSeventhImplementationId, &runtime, &seventh_output,
          &seventh_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  seventh_result != 0 &&
                  seventh_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  seventh_output.retired_instructions == 8U &&
                  prepared.main.retired_cycles == 54U &&
                  prepared.main.pc == kSeventhTarget &&
                  prepared.main.read_gpr(4U) == kSecondOutputArgument &&
                  prepared.main.read_gpr(5U) == 2U &&
                  prepared.main.read_gpr(31U) == kSeventhLink &&
                  runtime.quiescent_for_handoff(),
              "direct second-output call did not reach its boundary");
    }
    {
      auto* boundary =
          pcorpus::cpu_branch_first_output_boundary(prepared);
      require(boundary != nullptr,
              "direct non-ra setup lost its second output boundary");
      pcpu::CooperativeScheduler scheduler;
      const auto observed = scheduler.run(
          prepared.main, prepared.media_engine, *prepared.memory,
          pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
          boundary);
      const auto serviced =
          pcorpus::service_cpu_branch_second_output(prepared);
      require(observed.reason == pcpu::StopReason::InstructionBoundary &&
                  observed.instructions == 0U && serviced.serviced(),
              "direct non-ra setup did not obtain a second-output receipt");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 7U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kEighthImplementationId, &runtime, &eighth_output,
          &eighth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  eighth_result != 0 &&
                  eighth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  eighth_output.retired_instructions == 7U &&
                  prepared.main.retired_cycles == 61U &&
                  prepared.main.pc == kNinthEntry &&
                  prepared.main.read_gpr(2U) == kEighthLink &&
                  prepared.main.read_gpr(31U) == kEighthEntry &&
                  runtime.quiescent_for_handoff(),
              "direct non-ra JALR did not reach its normal target");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kNinthImplementationId, &runtime, &ninth_output, &ninth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  ninth_result != 0 &&
                  ninth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  ninth_output.retired_instructions == 8U &&
                  prepared.main.retired_cycles == 69U &&
                  prepared.main.pc == kNinthTarget &&
                  prepared.main.read_gpr(4U) == kThirdOutputArgument &&
                  prepared.main.read_gpr(5U) == kEighthLink &&
                  prepared.main.read_gpr(31U) == kNinthLink &&
                  runtime.quiescent_for_handoff(),
              "direct third-output call did not reach its boundary");
    }
    {
      auto* boundary =
          pcorpus::cpu_branch_first_output_boundary(prepared);
      require(boundary != nullptr,
              "direct ordered non-ra setup lost its third output boundary");
      pcpu::CooperativeScheduler scheduler;
      const auto observed = scheduler.run(
          prepared.main, prepared.media_engine, *prepared.memory,
          pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
          boundary);
      const auto serviced =
          pcorpus::service_cpu_branch_third_output(prepared);
      require(observed.reason == pcpu::StopReason::InstructionBoundary &&
                  observed.instructions == 0U && serviced.serviced(),
              "direct ordered non-ra setup lacked a third-output receipt");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 7U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kTenthImplementationId, &runtime, &tenth_output, &tenth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  tenth_result != 0 &&
                  tenth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  tenth_output.retired_instructions == 7U &&
                  prepared.main.retired_cycles == 76U &&
                  prepared.main.pc == kEleventhEntry &&
                  prepared.main.read_gpr(2U) == 1U &&
                  prepared.main.read_gpr(9U) == kTenthTarget &&
                  prepared.main.read_gpr(10U) == kTenthEntry &&
                  prepared.main.read_gpr(31U) == kTenthEntry &&
                  runtime.quiescent_for_handoff(),
              "direct ordered non-ra JALR did not preserve delay ordering");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kEleventhImplementationId, &runtime, &eleventh_output,
          &eleventh_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  eleventh_result != 0 &&
                  eleventh_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  eleventh_output.retired_instructions == 8U &&
                  prepared.main.retired_cycles == 84U &&
                  prepared.main.pc == kEleventhTarget &&
                  prepared.main.read_gpr(4U) == kFourthOutputArgument &&
                  prepared.main.read_gpr(5U) == 1U &&
                  prepared.main.read_gpr(31U) == kEleventhLink &&
                  runtime.quiescent_for_handoff(),
              "direct fourth-output call did not reach its boundary");
    }
    {
      auto* boundary =
          pcorpus::cpu_branch_first_output_boundary(prepared);
      require(boundary != nullptr,
              "direct alias setup lost its fourth output boundary");
      pcpu::CooperativeScheduler scheduler;
      const auto observed = scheduler.run(
          prepared.main, prepared.media_engine, *prepared.memory,
          pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
          boundary);
      const auto serviced =
          pcorpus::service_cpu_branch_fourth_output(prepared);
      require(observed.reason == pcpu::StopReason::InstructionBoundary &&
                  observed.instructions == 0U && serviced.serviced(),
              "direct alias setup lacked a fourth-output receipt");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 7U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kTwelfthImplementationId, &runtime, &twelfth_output,
          &twelfth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  twelfth_result != 0 &&
                  twelfth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  twelfth_output.retired_instructions == 7U &&
                  prepared.main.retired_cycles == 91U &&
                  prepared.main.pc == kThirteenthEntry &&
                  prepared.main.read_gpr(2U) == 29U &&
                  prepared.main.read_gpr(8U) == kTwelfthLink &&
                  prepared.main.read_gpr(10U) == kTwelfthEntry &&
                  prepared.main.read_gpr(31U) == kTwelfthEntry &&
                  runtime.quiescent_for_handoff(),
              "direct alias JALR did not use its pre-write target");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kThirteenthImplementationId, &runtime, &thirteenth_output,
          &thirteenth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  thirteenth_result != 0 &&
                  thirteenth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  thirteenth_output.retired_instructions == 8U &&
                  prepared.main.retired_cycles == 99U &&
                  prepared.main.pc == kThirteenthTarget &&
                  prepared.main.read_gpr(2U) == 0x08820000U &&
                  prepared.main.read_gpr(4U) == kFifthOutputArgument &&
                  prepared.main.read_gpr(5U) == 2U &&
                  prepared.main.read_gpr(8U) == kTwelfthLink &&
                  prepared.main.read_gpr(31U) == kThirteenthLink &&
                  runtime.quiescent_for_handoff(),
              "direct fifth-output call did not reach its boundary");
    }
    {
      auto* boundary =
          pcorpus::cpu_branch_first_output_boundary(prepared);
      require(boundary != nullptr,
              "direct BLTZAL setup lost its fifth output boundary");
      pcpu::CooperativeScheduler scheduler;
      const auto observed = scheduler.run(
          prepared.main, prepared.media_engine, *prepared.memory,
          pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
          boundary);
      const auto serviced =
          pcorpus::service_cpu_branch_fifth_output(prepared);
      require(observed.reason == pcpu::StopReason::InstructionBoundary &&
                  observed.instructions == 0U && serviced.serviced(),
              "direct BLTZAL setup lacked a fifth-output receipt");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 5U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kFourteenthImplementationId, &runtime, &fourteenth_output,
          &fourteenth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  fourteenth_result != 0 &&
                  fourteenth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  fourteenth_output.retired_instructions == 5U &&
                  prepared.main.retired_cycles == 104U &&
                  prepared.main.pc == kFifteenthEntry &&
                  prepared.main.read_gpr(29U) == kThirdStack &&
                  prepared.main.read_gpr(30U) == kStack &&
                  prepared.main.read_gpr(31U) == kFourteenthTarget &&
                  runtime.quiescent_for_handoff(),
              "direct BLTZAL return did not reach its caller");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 2U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kFifteenthImplementationId, &runtime, &fifteenth_output,
          &fifteenth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  fifteenth_result != 0 &&
                  fifteenth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  fifteenth_output.retired_instructions == 2U &&
                  prepared.main.retired_cycles == 106U &&
                  prepared.main.pc == kSixteenthEntry &&
                  prepared.main.read_gpr(31U) == kFifteenthLink &&
                  runtime.quiescent_for_handoff(),
              "direct BLTZAL caller did not reach its shared callee");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 11U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kSixteenthImplementationId, &runtime, &sixteenth_output,
          &sixteenth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  sixteenth_result != 0 &&
                  sixteenth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  sixteenth_output.retired_instructions == 11U &&
                  prepared.main.retired_cycles == 117U &&
                  prepared.main.pc == kSeventeenthEntry &&
                  prepared.main.read_gpr(8U) == 0xffffffffU &&
                  prepared.main.read_gpr(10U) == kFifteenthLink &&
                  prepared.main.read_gpr(31U) == 2U &&
                  prepared.main.read_gpr(29U) == kFourthStack &&
                  prepared.main.read_gpr(30U) == kFourthStack &&
                  runtime.quiescent_for_handoff(),
              "direct BLTZAL did not preserve link-before-delay ordering");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kSeventeenthImplementationId, &runtime, &seventeenth_output,
          &seventeenth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  seventeenth_result != 0 &&
                  seventeenth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  seventeenth_output.retired_instructions == 8U &&
                  prepared.main.retired_cycles == 125U &&
                  prepared.main.pc == kSeventeenthTarget &&
                  prepared.main.read_gpr(2U) == 0xffffffffU &&
                  prepared.main.read_gpr(4U) == kSixthOutputArgument &&
                  prepared.main.read_gpr(5U) == 2U &&
                  prepared.main.read_gpr(31U) == kSeventeenthLink &&
                  runtime.quiescent_for_handoff(),
              "direct sixth-output call did not reach its boundary");
    }
    {
      auto* boundary =
          pcorpus::cpu_branch_first_output_boundary(prepared);
      require(boundary != nullptr,
              "direct BLTZALL setup lost its sixth output boundary");
      pcpu::CooperativeScheduler scheduler;
      const auto observed = scheduler.run(
          prepared.main, prepared.media_engine, *prepared.memory,
          pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
          boundary);
      const auto serviced =
          pcorpus::service_cpu_branch_sixth_output(prepared);
      require(observed.reason == pcpu::StopReason::InstructionBoundary &&
                  observed.instructions == 0U && serviced.serviced(),
              "direct BLTZALL setup lacked a sixth-output receipt");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 6U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kEighteenthImplementationId, &runtime, &eighteenth_output,
          &eighteenth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  eighteenth_result != 0 &&
                  eighteenth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  eighteenth_output.retired_instructions == 6U &&
                  prepared.main.retired_cycles == 131U &&
                  prepared.main.pc == kNineteenthEntry &&
                  prepared.main.read_gpr(8U) == 0xffffffffU &&
                  prepared.main.read_gpr(10U) == kEighteenthEntry &&
                  prepared.main.read_gpr(31U) == 2U &&
                  runtime.quiescent_for_handoff(),
              "direct BLTZALL did not preserve link-before-delay ordering");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kNineteenthImplementationId, &runtime, &nineteenth_output,
          &nineteenth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  nineteenth_result != 0 &&
                  nineteenth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  nineteenth_output.retired_instructions == 8U &&
                  prepared.main.retired_cycles == 139U &&
                  prepared.main.pc == kNineteenthTarget &&
                  prepared.main.read_gpr(2U) == 0x08820000U &&
                  prepared.main.read_gpr(4U) ==
                      kSeventhOutputArgument &&
                  prepared.main.read_gpr(5U) == 2U &&
                  prepared.main.read_gpr(31U) == kNineteenthLink &&
                  runtime.quiescent_for_handoff(),
              "direct seventh-output call did not reach its boundary");
    }
    {
      auto* boundary =
          pcorpus::cpu_branch_first_output_boundary(prepared);
      require(boundary != nullptr,
              "direct BGEZAL setup lost its seventh output boundary");
      pcpu::CooperativeScheduler scheduler;
      const auto observed = scheduler.run(
          prepared.main, prepared.media_engine, *prepared.memory,
          pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
          boundary);
      const auto serviced =
          pcorpus::service_cpu_branch_seventh_output(prepared);
      require(observed.reason == pcpu::StopReason::InstructionBoundary &&
                  observed.instructions == 0U && serviced.serviced(),
              "direct BGEZAL setup lacked a seventh-output receipt");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 5U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kTwentiethImplementationId, &runtime, &twentieth_output,
          &twentieth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  twentieth_result != 0 &&
                  twentieth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  twentieth_output.retired_instructions == 5U &&
                  prepared.main.retired_cycles == 144U &&
                  prepared.main.pc == kTwentyFirstEntry &&
                  prepared.main.read_gpr(29U) == kFourthStack &&
                  prepared.main.read_gpr(30U) == kStack &&
                  prepared.main.read_gpr(31U) == kTwentiethTarget &&
                  runtime.quiescent_for_handoff(),
              "direct BGEZAL return did not reach its caller");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 2U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kTwentyFirstImplementationId, &runtime, &twenty_first_output,
          &twenty_first_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  twenty_first_result != 0 &&
                  twenty_first_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  twenty_first_output.retired_instructions == 2U &&
                  prepared.main.retired_cycles == 146U &&
                  prepared.main.pc == kTwentySecondEntry &&
                  prepared.main.read_gpr(31U) == kTwentyFirstLink &&
                  runtime.quiescent_for_handoff(),
              "direct BGEZAL caller did not reach its shared callee");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 11U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kTwentySecondImplementationId, &runtime,
          &twenty_second_output, &twenty_second_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  twenty_second_result != 0 &&
                  twenty_second_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  twenty_second_output.retired_instructions == 11U &&
                  prepared.main.retired_cycles == 157U &&
                  prepared.main.pc == kTwentyThirdEntry &&
                  prepared.main.read_gpr(8U) == 0U &&
                  prepared.main.read_gpr(10U) == kTwentyFirstLink &&
                  prepared.main.read_gpr(31U) == 2U &&
                  prepared.main.read_gpr(29U) == kFifthStack &&
                  prepared.main.read_gpr(30U) == kFifthStack &&
                  runtime.quiescent_for_handoff(),
              "direct BGEZAL did not preserve link-before-delay ordering");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kTwentyThirdImplementationId, &runtime,
          &twenty_third_output, &twenty_third_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  twenty_third_result != 0 &&
                  twenty_third_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  twenty_third_output.retired_instructions == 8U &&
                  prepared.main.retired_cycles == 165U &&
                  prepared.main.pc == kTwentyThirdTarget &&
                  prepared.main.read_gpr(2U) == 0xffffffffU &&
                  prepared.main.read_gpr(4U) ==
                      kEighthOutputArgument &&
                  prepared.main.read_gpr(5U) == 2U &&
                  prepared.main.read_gpr(31U) == kTwentyThirdLink &&
                  runtime.quiescent_for_handoff(),
              "direct eighth-output call did not reach its boundary");
    }
    {
      auto* boundary =
          pcorpus::cpu_branch_first_output_boundary(prepared);
      require(boundary != nullptr,
              "direct BGEZALL setup lost its eighth output boundary");
      pcpu::CooperativeScheduler scheduler;
      const auto observed = scheduler.run(
          prepared.main, prepared.media_engine, *prepared.memory,
          pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
          boundary);
      const auto serviced =
          pcorpus::service_cpu_branch_eighth_output(prepared);
      require(observed.reason == pcpu::StopReason::InstructionBoundary &&
                  observed.instructions == 0U && serviced.serviced(),
              "direct BGEZALL setup lacked an eighth-output receipt");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 6U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kTwentyFourthImplementationId, &runtime,
          &twenty_fourth_output, &twenty_fourth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  twenty_fourth_result != 0 &&
                  twenty_fourth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  twenty_fourth_output.retired_instructions == 6U &&
                  prepared.main.retired_cycles == 171U &&
                  prepared.main.pc == kTwentyFifthEntry &&
                  prepared.main.read_gpr(8U) == 0U &&
                  prepared.main.read_gpr(10U) == kTwentyThirdLink &&
                  prepared.main.read_gpr(31U) == 2U &&
                  runtime.quiescent_for_handoff(),
              "direct BGEZALL did not preserve link-before-delay ordering");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kTwentyFifthImplementationId, &runtime,
          &twenty_fifth_output, &twenty_fifth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  twenty_fifth_result != 0 &&
                  twenty_fifth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  twenty_fifth_output.retired_instructions == 8U &&
                  prepared.main.retired_cycles == 179U &&
                  prepared.main.pc == kTwentyFifthTarget &&
                  prepared.main.read_gpr(4U) == kNinthOutputArgument &&
                  prepared.main.read_gpr(5U) == 2U &&
                  prepared.main.read_gpr(31U) == kTwentyFifthLink &&
                  runtime.quiescent_for_handoff(),
              "direct ninth-output call did not reach its boundary");
    }
    {
      auto* boundary =
          pcorpus::cpu_branch_first_output_boundary(prepared);
      require(boundary != nullptr,
              "direct final-return setup lost its ninth output boundary");
      pcpu::CooperativeScheduler scheduler;
      const auto observed = scheduler.run(
          prepared.main, prepared.media_engine, *prepared.memory,
          pcpu::Interpreter{}, 1U, pcpu::InstructionTiming{}, nullptr,
          boundary);
      const auto serviced =
          pcorpus::service_cpu_branch_ninth_output(prepared);
      require(observed.reason == pcpu::StopReason::InstructionBoundary &&
                  observed.instructions == 0U && serviced.serviced() &&
                  serviced.transcript ==
                      "bgezall: ra order: 00000002\n",
              "direct final-return setup lacked a ninth-output receipt");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 5U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kTwentySixthImplementationId, &runtime,
          &twenty_sixth_output, &twenty_sixth_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  twenty_sixth_result != 0 &&
                  twenty_sixth_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  twenty_sixth_output.retired_instructions == 5U &&
                  prepared.main.retired_cycles == 184U &&
                  prepared.main.pc == kTwentySeventhEntry &&
                  prepared.main.read_gpr(31U) == kTwentySixthTarget &&
                  runtime.quiescent_for_handoff(),
              "direct final function return did not reach main epilogue");
    }
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 7U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kTwentySeventhImplementationId, &runtime,
          &twenty_seventh_output, &twenty_seventh_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  twenty_seventh_result != 0 &&
                  twenty_seventh_output.reason ==
                      PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                  twenty_seventh_output.retired_instructions == 7U &&
                  prepared.main.retired_cycles == 191U &&
                  prepared.main.pc == kSentinel &&
                  prepared.main.next_pc == kSentinel + 4U &&
                  prepared.main.read_gpr(2U) == 0U &&
                  prepared.main.read_gpr(29U) == kInitialStack &&
                  prepared.main.read_gpr(31U) == kSentinel &&
                  runtime.quiescent_for_handoff(),
              "direct cpu_branch chain did not reach its cycle-191 sentinel");
    }
    require_second_block_stack_state(prepared, 2U);
    require_third_block_stack_state(prepared, 2U);
    require_fourth_block_stack_state(prepared, 2U);
    require_fifth_block_stack_state(prepared, 2U);
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    prepared.main.pc = kSecondEntry;
    prepared.main.next_pc = kSecondEntry + 4U;
    prepared.main.provenance.edge = "stale second-block edge";
    const auto state_before = prepared.main;
    const auto memory_before = prepared.memory->cosim_checkpoint();
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 11U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kSecondImplementationId, &runtime, &output, &generated_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH &&
                  output.retired_instructions == 0U,
              "stale cpu_branch second-block provenance reached generated code");
    }
    require(pcpu::same_cpu_state(prepared.main, state_before) &&
                prepared.memory->cosim_checkpoint() == memory_before,
            "rejected cpu_branch second-block provenance changed CPU or memory");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    prepared.main.pc = kThirdEntry;
    prepared.main.next_pc = kThirdEntry + 4U;
    prepared.main.provenance.edge = "stale third-block edge";
    const auto state_before = prepared.main;
    const auto memory_before = prepared.memory->cosim_checkpoint();
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kThirdImplementationId, &runtime, &output, &generated_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH &&
                  output.retired_instructions == 0U,
              "stale cpu_branch third-block provenance reached generated code");
    }
    require(pcpu::same_cpu_state(prepared.main, state_before) &&
                prepared.memory->cosim_checkpoint() == memory_before,
            "rejected cpu_branch third-block provenance changed CPU or memory");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    prepared.main.pc = kFourthEntry;
    prepared.main.next_pc = kFourthEntry + 4U;
    prepared.main.provenance.edge = "stale return-block edge";
    const auto state_before = prepared.main;
    const auto memory_before = prepared.memory->cosim_checkpoint();
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 5U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kFourthImplementationId, &runtime, &output, &generated_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH &&
                  output.retired_instructions == 0U,
              "stale cpu_branch return provenance reached generated code");
    }
    require(pcpu::same_cpu_state(prepared.main, state_before) &&
                prepared.memory->cosim_checkpoint() == memory_before,
            "rejected return provenance changed CPU or memory");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    prepared.main.pc = kSixthEntry;
    prepared.main.next_pc = kSixthEntry + 4U;
    prepared.main.provenance.edge = "stale test_jalr edge";
    const auto state_before = prepared.main;
    const auto memory_before = prepared.memory->cosim_checkpoint();
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 12U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kSixthImplementationId, &runtime, &output, &generated_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH &&
                  output.retired_instructions == 0U,
              "stale test_jalr provenance reached generated code");
    }
    require(pcpu::same_cpu_state(prepared.main, state_before) &&
                prepared.memory->cosim_checkpoint() == memory_before,
            "rejected test_jalr provenance changed CPU or memory");
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    prepared.main.pc = kSeventhEntry;
    prepared.main.next_pc = kSeventhEntry + 4U;
    prepared.main.provenance.edge = "stale second-output edge";
    const auto state_before = prepared.main;
    const auto memory_before = prepared.memory->cosim_checkpoint();
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 8U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kSeventhImplementationId, &runtime, &output, &generated_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH &&
                  output.retired_instructions == 0U,
              "stale second-output provenance reached generated code");
    }
    require(pcpu::same_cpu_state(prepared.main, state_before) &&
                prepared.memory->cosim_checkpoint() == memory_before,
            "rejected second-output provenance changed CPU or memory");
  }
  {
    struct Probe final {
      std::uint32_t implementation;
      std::uint32_t entry;
      std::size_t budget;
    };
    constexpr std::array<Probe, 20> kProbes{{
        {kEighthImplementationId, kEighthEntry, 7U},
        {kNinthImplementationId, kNinthEntry, 8U},
        {kTenthImplementationId, kTenthEntry, 7U},
        {kEleventhImplementationId, kEleventhEntry, 8U},
        {kTwelfthImplementationId, kTwelfthEntry, 7U},
        {kThirteenthImplementationId, kThirteenthEntry, 8U},
        {kFourteenthImplementationId, kFourteenthEntry, 5U},
        {kFifteenthImplementationId, kFifteenthEntry, 2U},
        {kSixteenthImplementationId, kSixteenthEntry, 11U},
        {kSeventeenthImplementationId, kSeventeenthEntry, 8U},
        {kEighteenthImplementationId, kEighteenthEntry, 6U},
        {kNineteenthImplementationId, kNineteenthEntry, 8U},
        {kTwentiethImplementationId, kTwentiethEntry, 5U},
        {kTwentyFirstImplementationId, kTwentyFirstEntry, 2U},
        {kTwentySecondImplementationId, kTwentySecondEntry, 11U},
        {kTwentyThirdImplementationId, kTwentyThirdEntry, 8U},
        {kTwentyFourthImplementationId, kTwentyFourthEntry, 6U},
        {kTwentyFifthImplementationId, kTwentyFifthEntry, 8U},
        {kTwentySixthImplementationId, kTwentySixthEntry, 5U},
        {kTwentySeventhImplementationId, kTwentySeventhEntry, 7U},
    }};
    for (const auto& probe : kProbes) {
      auto prepared =
          pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
      require(prepared.ready(), prepared.detail);
      prepared.main.pc = probe.entry;
      prepared.main.next_pc = probe.entry + 4U;
      prepared.main.provenance.edge = "stale non-ra edge";
      const auto state_before = prepared.main;
      const auto memory_before = prepared.memory->cosim_checkpoint();
      PspCompiledExitV1 output{};
      int generated_result = 1;
      {
        PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                   pcpu::InstructionTiming{}, probe.budget);
        const auto status = psprecomp_generated_cpu_branch_invoke(
            probe.implementation, &runtime, &output, &generated_result);
        require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                    generated_result == 0 &&
                    output.reason ==
                        PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH &&
                    output.retired_instructions == 0U,
                "stale non-ra provenance reached generated code");
      }
      require(pcpu::same_cpu_state(prepared.main, state_before) &&
                  prepared.memory->cosim_checkpoint() == memory_before,
              "rejected non-ra provenance changed CPU or memory");
    }
  }
  {
    struct Probe final {
      std::uint32_t implementation;
      std::uint32_t entry;
      std::size_t budget;
    };
    constexpr std::array<Probe, 20> kProbes{{
        {kEighthImplementationId, kEighthEntry, 7U},
        {kNinthImplementationId, kNinthEntry, 8U},
        {kTenthImplementationId, kTenthEntry, 7U},
        {kEleventhImplementationId, kEleventhEntry, 8U},
        {kTwelfthImplementationId, kTwelfthEntry, 7U},
        {kThirteenthImplementationId, kThirteenthEntry, 8U},
        {kFourteenthImplementationId, kFourteenthEntry, 5U},
        {kFifteenthImplementationId, kFifteenthEntry, 2U},
        {kSixteenthImplementationId, kSixteenthEntry, 11U},
        {kSeventeenthImplementationId, kSeventeenthEntry, 8U},
        {kEighteenthImplementationId, kEighteenthEntry, 6U},
        {kNineteenthImplementationId, kNineteenthEntry, 8U},
        {kTwentiethImplementationId, kTwentiethEntry, 5U},
        {kTwentyFirstImplementationId, kTwentyFirstEntry, 2U},
        {kTwentySecondImplementationId, kTwentySecondEntry, 11U},
        {kTwentyThirdImplementationId, kTwentyThirdEntry, 8U},
        {kTwentyFourthImplementationId, kTwentyFourthEntry, 6U},
        {kTwentyFifthImplementationId, kTwentyFifthEntry, 8U},
        {kTwentySixthImplementationId, kTwentySixthEntry, 5U},
        {kTwentySeventhImplementationId, kTwentySeventhEntry, 7U},
    }};
    for (const auto& probe : kProbes) {
      auto prepared =
          pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
      require(prepared.ready(), prepared.detail);
      prepared.main.pc = probe.entry;
      prepared.main.next_pc = probe.entry + 4U;
      prepared.main.in_delay_slot = true;
      prepared.main.delay_slot_owner_pc = probe.entry - 4U;
      const auto state_before = prepared.main;
      const auto memory_before = prepared.memory->cosim_checkpoint();
      PspCompiledExitV1 output{};
      int generated_result = 1;
      {
        PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                   pcpu::InstructionTiming{}, probe.budget);
        const auto status = psprecomp_generated_cpu_branch_invoke(
            probe.implementation, &runtime, &output, &generated_result);
        require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                    generated_result == 0 &&
                    output.reason ==
                        PSPRECOMP_COMPILED_EXIT_DELAY_STATE_MISMATCH &&
                    output.retired_instructions == 0U,
                "normal non-ra entry accepted a fabricated delay frontier");
      }
      require(pcpu::same_cpu_state(prepared.main, state_before) &&
                  prepared.memory->cosim_checkpoint() == memory_before,
              "rejected non-ra delay frontier changed CPU or memory");
    }
  }
  {
    auto prepared =
        pcorpus::prepare_cpu_branch_first_block(PSP_CPU_BRANCH_PRX);
    require(prepared.ready(), prepared.detail);
    prepared.main.pc = kSixthEntry;
    prepared.main.next_pc = kFourthTarget;
    prepared.main.in_delay_slot = true;
    prepared.main.delay_slot_owner_pc = kFourthJr;
    const auto state_before = prepared.main;
    const auto memory_before = prepared.memory->cosim_checkpoint();
    PspCompiledExitV1 output{};
    int generated_result = 1;
    {
      PspCompiledRuntime runtime(prepared.main, *prepared.memory,
                                 pcpu::InstructionTiming{}, 12U);
      const auto status = psprecomp_generated_cpu_branch_invoke(
          kSixthImplementationId, &runtime, &output, &generated_result);
      require(status == PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
                  generated_result == 0 &&
                  output.reason ==
                      PSPRECOMP_COMPILED_EXIT_DELAY_STATE_MISMATCH &&
                  output.retired_instructions == 0U,
              "normal test_jalr route accepted the prior JR delay frontier");
    }
    require(pcpu::same_cpu_state(prepared.main, state_before) &&
                prepared.memory->cosim_checkpoint() == memory_before,
            "rejected shared-PC delay frontier changed CPU or memory");
  }
}

}  // namespace

int main() {
  try {
    manifest_is_exact_hash_pinned_data();
    synthetic_bltzall_taken_and_annul_match();
    synthetic_bgezal_sign_alias_and_delay_match();
    synthetic_bgezall_sign_alias_annul_and_delay_match();
    synthetic_bltzal_sign_and_unconditional_link_match();
    exact_bgezall_ninth_output_and_completion_match();
    exact_call_and_delay_frontiers_match();
    exact_second_block_frontiers_match();
    exact_third_block_frontiers_match();
    first_output_boundary_services_and_resumes_exactly();
    exact_return_block_frontiers_match();
    exact_jalr_caller_and_entry_frontiers_match();
    exact_second_output_call_frontiers_and_service_match();
    exact_nonra_jalr_and_third_output_match();
    exact_ordered_nonra_jalr_and_fourth_output_match();
    exact_alias_jalr_and_fifth_output_match();
    exact_bltzal_and_sixth_output_match();
    exact_bltzall_and_seventh_output_match();
    exact_bgezal_and_eighth_output_match();
    live_jal_content_mismatch_replays_exactly();
    live_second_delay_content_mismatch_replays_exactly();
    live_second_lw_and_jal_mismatches_replay_exactly();
    live_third_block_mismatches_replay_exactly();
    live_return_block_mismatches_replay_exactly();
    live_jalr_path_mismatches_replay_exactly();
    live_nonra_path_mismatches_replay_exactly();
    live_ordered_nonra_path_mismatches_replay_exactly();
    live_alias_path_mismatches_replay_exactly();
    live_bltzal_path_mismatches_replay_exactly();
    live_bltzall_path_mismatches_replay_exactly();
    live_bgezal_path_mismatches_replay_exactly();
    live_bgezall_path_mismatches_replay_exactly();
    live_final_return_mismatches_replay_exactly();
    distinct_store_sources_match();
    direct_invocation_and_provenance_rejection();
    std::cout << "compiled cpu_branch twenty-seven-block complete tests passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "compiled cpu_branch twenty-seven-block complete test failed: "
              << exception.what() << '\n';
    return EXIT_FAILURE;
  }
}
