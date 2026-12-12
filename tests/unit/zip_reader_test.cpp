#include "core/zip_reader.h"

#include <optional>

#include "test.h"
#include "zip_builder.h"

using namespace sill;
using namespace ziptest;

namespace {

bool Fails(const std::vector<Item>& items, const ZipLimits& limits = {}) {
  return !ReadZip(Zip(items), limits).has_value();
}

bool NameFails(const std::string& name) { return Fails({{.name = name, .data = "x"}}); }

// Text made by a simple rule, 42839 bytes: a dynamic-Huffman block with back-references.
std::string BigText() {
  static const char* const kWords[] = {"alpha", "beta", "gamma", "delta", "omega",
                                       "sill",  "tab",  "page",  "zip",   "file"};
  std::string out;
  uint32_t x = 12345;
  for (int i = 0; i < 3000; ++i) {
    x = (x * 1103515245u + 12345u) & 0x7FFFFFFFu;
    out += std::string(kWords[(x >> 8) % 10]) + ' ' + std::to_string(x % 1000) + ' ' +
           kWords[(x >> 16) % 10] + '\n';
  }
  return out;
}

// BigText() through raw deflate at level 9 (python zlib.compressobj(9, DEFLATED, -15) or Perl
// Compress::Zlib); the first block has type 2, dynamic Huffman.
const char* const kBigDeflatedHex =
    "755d4bb224396edcf729de11081000c1e3944cadd198f598c64cb3d2e9954cfedc59d2aeabf365460483040187bb"
    "f3d75ffffccf5f3f51e2e77ffefecf3ffef9eb6f7ffeb4e6df7ffcfa7ed4d57ec6fffee3f3bf7ebc55f8485ade8f"
    "ccfbcf7ffffdafbffef8f73ffffad7e7b3ae3ffff6e7bf7efd31fedf4febf5e76fbffef18f5f7ffcc7dffffaf3a7"
    "4af9f9fec4bca0449b7f3b7e47cdf04fa5b79ff11f7ffcebd7bffda47eaf3efed39bcc6b7f7fbf6bce8b8f9ff9f1"
    "9c0ff0fd282d7ebeb7b46edab5addf1f576b59e036bbc9cfe7c7fff8af7ffcf9b7cf5fc67a84f9c5cfa87c2ff1fd"
    "f24f2d76efb97b85ef3529f7a32cedfbd1fc56f358171fcf10e63fdfaf7cffb2fafac5f151db9fcc9f2ceb11e6d8"
    "b6cfe560f85ab5ef25e63fb2e2afc4fa99efb8b4ecebeadfa7ad62eb67c7e5e573a3f35fdfbfb5cf57c78f7e1f4f"
    "fb7c0773204c75fdccbc1d7759dffcfe6cb49803357fb5c303eb7c65e33fa5d36f34d1f9a5f9bc9ff770df91d5fd"
    "f86be8b5e17bf192308acd1b8d9526fdb0ea9a4ef39fd1d62dcdb12bbec6f53bf534e34cb7d0ca1fad7fcd9fa99f"
    "8bc2dcd75ee08ef4f32e61f4aad2fd7da6f7f706e6bfc6c2f8fed05a35eb2aeb9b72ef672c0b7cb3adcc9f594392"
    "edfb97eb5ecbf74dae9745cf5f23ee4a912eeb7aebd6acd0bfabd0bd662ff81a4ce6da99b3e773abdfcb7cc7d5bc"
    "dd091a9fb739dfed7c9bf2199eefaf7ebf989f6505231965aee4b5203f2be4fbab6b1ec49aeadfc78ccfc0e26865"
    "91ef57e7df465b03bb867285b81962d4705964c81adab94a380af4ee309a99f8a66b3ade5ff73d7edf471b53e80c"
    "d067ba7fff724d98b6dfe678b77505e3190d2b5e5dda8e1f6b3aa7dc9115992f7a86d84f1cb8f15132f1b5b72238"
    "7b5212a3d2893ddf8916f080f9b91cdcb659e0cc6e5de0a5d74f00c1e9f18975f0cf90bda6f725e70dccf92241c1"
    "21a4c12ce8a9101caa0b7c6667e0a2b61b077bb7f514f3cd6485d73f42cffcf07b719aabb9f78eef5f7adf416bbe"
    "c392776b9236dfee0c164153b145c570b696cd9ad386a31d9523bd76a7c572b6ab79e7b603c4fc5465cfc615542b"
    "8e8d6b81397f2e3b6f513f2384b72c9ff87c2f64147f7b913bcffcb3b0be833083afe350ea5992df37123bbace65"
    "26468f564ba57d7aef227ba1d1ee9b5e60aab5daef3bab2d3836ef893017619b6b64ee5495c6a0eecde0fb9775e5"
    "026b0a36c8827ac54dadd90a59f3993f4b046eb47da602c44cadf4ccd902c376489d4fb5f651c39cc61adcf80eaf"
    "2b0ab40a8b69a41f7891f86c23984b98ad4799bb4370d01f3176cfe3ec72738048dce4bb39c6536b05669a9e815d"
    "2bd683a30f2da3b18fc073cacd11acacd9beb7f20ed3493e41ebccc2b14e70f29826645d698e5b41359efade716b"
    "1f89ebf70ee6cd0a86f0beb6cb35273fcbebae11b7bc0bc1ca8a76339e45604a9b56e15536a5d03456c98ddbde61"
    "7565540cb7f9ec05d1719073ddeace73e84fd356bab0b6e0f49bb07e72fa1d43a53accec1686af4d95b39311d16f"
    "2a11155e9526a74b2215d64fa53b6d9f187b935257ca2ce586f75ef0cfdc218d1bab035ea8958e19e008b1df7f7e"
    "13d29d42cc252f0181cdf62c5df1a816cad4e88a2bc59a21461a07364f586f9ef412c3b14cf25a3144dafee68e4f"
    "826fb807eec51d074a944620ceea58fb76bb098645bfc3e185ea858c4697d08467ce7e27b144c02636b649f8bb46"
    "f7a21d12dcf4c429658169d0c85bcfeb368aaa63edef8f6a62d0740f7cd9ad6166d74bd00cee4fa82e38121cdf2c"
    "e01dd6f5bdf90f1ecbefadcc37fd2993ceae3432f21b2b7882b6e818e6bc19ede2618dd71d647923ebb8fba07ae2"
    "ebab8ea9aaa461aada2ba50eb51a2cd8de3bbef89a8983119fefc23f65ed18df1bea5a311d53a30c581a8c8f5a50"
    "e41bb0c3d9795cb1c2adb5e2ceacca694e130a2f697907deb253a1e47b1b9baf251ae01e56f04f7947916e30d2d2"
    "57a63fffb218ed77e198afda79ce392d442031cd022332725658e04e932e45f06762a7d71396c18523671acc81b5"
    "26985dab623caa81604f568370544ba3e7aa5ab0be191516049d5a94aab352cfc21895e47eb5551d22b73ae4635d"
    "4e7ddb0332e691dfe07d68280e85e82ef977c6a7b77e5a50d04cd82d703a9a361a272d05a3af500d9219b0e88d32"
    "40dfa1f83b751befb59e9833b8ae0d670d61d002a98c92d95e04b334c061db39e71c2b87baef943a73e51820015d"
    "790b4bbfb956af46f3bdef20bed2924235b1348cb237aeae872c0d36805105dc3d56d7be31e32502139f8a038a95"
    "cc3b2ffcae512b8a43e4512991091c5c0fa16d2f575d3ddf60e38a532179290493794d58a37926cd2e5320edebbd"
    "7232773faabb905f41a1e2ac688ae164948ff7d9b562099a0e9f5911829d42efa4c8536acc0c25ca332b3b438ac6"
    "256bd63b54e5bcb02c1da741088135631dde34bbedd7be06bf354aab5bc1d8a11bd2dbc88922b8fb098b771de4ce"
    "c3d6be5a611cfb4172562056c1b557304bb152194a317ccd26bc8a6bc2e41c982e3cda185bc051f75eb57e5620c0"
    "0905ccbdabae2bece26fc6262cab7ba1b8d033613754c8dfa451801e7307f2c7011e6175be73aab987755ae15a60"
    "6354574a85075c756fceedfea558838a6140729809ab34dc7c5bd19b35a7382286c939901ec4fbee5308c667a300"
    "a40d90e68d3eceb163282315f3ff317dceacafbd41741a002b61a1d910e2dd59e7846d5b836e808ae1c21fd9dc9d"
    "2c23cfb913d4183f1c65e3798aa8849fb9286ce2e38ad08c48ac20770db796a1c18d5af2675e70303aeeb1353051"
    "514682a3267777e8ad1b54e21e10cb25b8f41d551c4c81aa10e93a656da69811c7b9e082b612d0106d8d8a11c454"
    "46b27a03344c998173521da4544e5581773fda0f18d8038b9f7e5a25df3d562b15275d091631c7424631039220b8"
    "3f22297bb7fdd5d91a30cc9d75e561f3f977336f6ddcf8bdf19407e21a65f849c6cd6e0e5585aa9188db2692da69"
    "513aa62f5d18deeb1a186e1b3d4fefc11869870515f944a30d3bcf3d8912aab40ea1b217c5bdb47abf0f3c9a0018"
    "71a408aec578726aeab064552c0809c59383fdecf60f3f2ad44e2dfc4e47a592ba567940cdc0bc277717e91bef54"
    "6f8191ab06dca050f24b380dc1f53b9204243ac10f9550ac281dab4bc7f8e07e12f9ba5fe57c0307b15e81da149f"
    "43b9c6a989b16394acb711bd41c37d79e16c27a96090a0169cacc473cd9fdd29d9b9187c565728ffc6ea8571ee54"
    "936ba3ec2f8e4741a9572aa147f281955ec768aea7b7b7b60544ac060808fd27bf1df10844c18d9a56059ae83512"
    "f2e984ae9dee9b9c81a33d715c93f64e39a8f30aca3861b3d43bb1b9a7b1abe33d750d47bf7b07e0b40776b68b40"
    "641d75ce19945a783f4a04aaeace5666c0dadf5b4117aacfdd239bff724c3a150abcbbf5efee1475c146d581e888"
    "24f5bd1c83fcaec7164ee9d8a89084e1ecd85b2d8cc678c35839ba6300dd0c5005425e286779caad01adc6a1b53a"
    "859d28e54cb7519453936e5557732639ecf375a3cddf8d259c9a847c4167a241523a7b60ea395c6753de4d060416"
    "0b63fca303002919af0eed1c9444b0fac8ec379c4a350a8986bc8f7151e03a148a9eb9e7c10ce7dc727026540c7e"
    "0784838a788db6ce9069d2005a25764be378df943b5e7eb6e855b3099047f4f422e7c69f0cc2d4bde9ad84b831a0"
    "38fa82506cc4eab87e13d434ec14084595f6ec97b2a1c8056906a618a654c204261cca459305ee257d43ae1317ea"
    "179eda85cfda380c7aa66d174cdfdd4069376c2758aecc12a6bc2b7612fb26a4cc7465f77426e89c08400d5400ea"
    "3cd8d4b551db7067a02b7184aca699c2e875115c5eb75afe4eed9564cda1ac50b5fa493e660e0913ac377c1d3d28"
    "677542e5e4b48f3679c0b1a25838e0ba33712a8dd3f02954b8d7d70a6207cd2f8a385607864a4340bca952e38052"
    "8430224375acf6468175e66fa59eccc802f0de06707df7ba2e88da0921938604b2d3939d11e82105dcfa63e32ebc"
    "3053f0de4388fe93580c07374217b96f3e727223c5b12d17c560a58d4ef9a93ea5d2dbf0cec32a94b7b6828d5955"
    "a40bec96deaeb70bac053f38d44a225269ff17b8a11e480f732ccd7b3398af44d2f0a69087a41090e254d5855586"
    "2413b758df35f6cc5394d6c458901765d9e5e0dc198510314b22a91c22ca2ca419d7cd835fae49d968d3df40eb06"
    "bd01f3b0dd809829504bc2aa4b85f09785a01cc1a913f820a6507fd6d5285d37f6f0a594ca335fa5cb2aeb10f5a3"
    "a73f78c777553996df63bb80bb8c06e9de29755601ea9cbe33941c71b7af568dfbc91dc6acee09be127b0118cd69"
    "6254e72beaa6f67c1f63270f9bf603a1b20ac3daad1464a3007d290f136416c32eb8f36c7c76352b3ba5e18d8375"
    "556655b646006de21e3d207ab8cce9e72f5c93e898b1369d5da67024b3eeb4f1b89e6d7a509f2e474eb1e6f75db6"
    "4e2246de5dad13c3f564e63b6181856a1da0c9d6a98bec4693aa766226194181a330a7d4b23325b071bdcb907997"
    "c619ee4e0457943b74cd19cc3793608387d8dc716a616ceaf4c43d10b05d1be4ee1b1aac25639a8cd7802d6007f2"
    "b9b121f7269ec4e8d05f4f6045944503f2b9cabdb2d878f937feac85b5189b98f859b9357b4dacd92b2670d181b3"
    "310a48e0ab9c3c6ced5ad423ed3d292365084556ab73f7f7b09cf5c095c1ecbcd3f258e9100e5adbf5ca7af12ba2"
    "7eb33609c8ab21f31b191ce410be68ab3b76437c5e2be9b63961ccc7d3012343b8e48a5d2ecc77690a7b801353d4"
    "d3a88b65c8f2da9df595be185287067c84dd9e8ecdeae4fde274ca16b8cddd5cb9836662446fd898c3262d2406c6"
    "d2b1466f0085b697736600c22ecad90624025fa031601da7589d371e5c8e8eee2a1268022bbc5e03b0a1bca96ff3"
    "72e7fae8c55f8185127436ea54d84db310e54af7a6bfffb83056469d5275c35dcb0fc77f1118f4de91766a6bda6a"
    "05cd47222ccf92b1ee01030293462017cf862de4d12387703faaa99b078ad84d054ef7f1bb6364de84288a306b19"
    "492011c4d66a3d003cb5d30a9ed3af21b21a09a9d4801b6e56d22f6b427781b2a6fbe9e8ce48ca94ee5a980b6c82"
    "4561afccf2ac8dea685162323a037df9005e0b735c6c166e879f3d834501dfe73c316071e684b33da07356ca547a"
    "01fc5318661814b9fb979b94b75a7d86435eb04bd03a961321d407d30392cdb9891dd60b6bccd622f589c6ea2022"
    "4ac1125776deb88141aaaa5ba102e7e0e4ab1766b05721615c0fc36a2518c64169d48e774954a5267cb344323481"
    "0a54ab8edd03be673b28afe21853fa6eb8789b36783de2f83d4981dde390de76f3912a5e45c4a8578cded293c874"
    "cee840c8537279a360bb09b6bbb2ab4c5823feffeeecaf5246798743265eedc4781e6d4ff89d6e44b3ec0bd29f7d"
    "0d657a288e66dd6bfa8a03ce2e5a0393ae8a85ce6e1fac37747a2c7b4e30f19fca3aa71823493bec48572f2a6e58"
    "55deec63ed788215429c903e5b54d811d78e35793bd9d544948291f74ea3da2f737de4739895f9e2f7ac39a0425d"
    "a7139b6799d43a215c9cf38c387b9a7483db851bdee168ed668602f4a25b3cb3c237edb3264c7e8497f034af2ef0"
    "b85e4a05dcae719e658da109cc09a421242e1dd07befa8c7d478d8759d5ac80d158d1e28baf20e197bec1ed4fe0c"
    "eb87c1428414ac3d1ab144554015eafed3a09e127be632419c2bd9cdeff50230b1f3c6297f6d1d96f3615b7ceb9b"
    "5562df9a15268f569ae89daa5d516ea71ce5c34eb69d55b100626df5d4e656d98918a1f537e9c34dfcb85baf4292"
    "bd281552a2c128c5028f248d239dbc99f708eb67b34ecd5b8e1c606e51ff986e13bbbff39d2b0aa5b9acca73e1d4"
    "54e86e92ee2658dc1e94b5c67a3416ec1654fe34a769938ad3ffb01116f6493ca50191c1ed1c906c812a89b56115"
    "ce8f896ddc1b910ea59312ac1d66e19abc28f5caa74d2287033dcbef27436b988a0efe1cb434ce849d6c3a1010ea"
    "caece6dd9df6eea2a62673b9f6ce3e273a8a5fea91d14e40cab0127290661307b23b92ca9eab4912335a8f32f5ca"
    "20f1f9472302e51007ba98ab60f15936e64004f1f13eb118345c22832308a29a0dd1ae767941fcd8a93212457a7d"
    "76ec0a8cba9998e69b46b3409002dc926c04445ba3fe861f09dd0d787b533173e0dd52912f07895c1955e56df676"
    "7ad7ea2cf0d8719093558fd176d0a0ee344120fe523da6ca944b8ede99efe750766f407933f858f338c616b81d47"
    "60726449f08e1e92a121d6517b619497151bf6f442516c3b0042dca18d75b1ccfaa2a4c01aca8947eb1349b1054b"
    "9d26cc3f193af79b6b54a29219912543799b5164618f7800452c524536916e96da8aef398399f42d50d2d793aa87"
    "c11684b2b91eedefb41a40a657c318531bd213dba67cace29e7aedd9610b4c5e5e56902bd582b8dd54926987c682"
    "13ab2392679d38adcb5a6838fafef26e0a7013ac2343b159a020821958c6c515800877502f8fe6342c8415b15a1b"
    "f11799326df506e8d1cb3a88621ee1c622f2e396396809908516e6c8ef36f1a22f53e2db599fa3c9acec8e05a47b"
    "01b493b9f65298f3354a68c8379b1bc5462f642261ce6bd61bcc92f1a8b81b75270ec669f83dccc1ed0d81725b49"
    "94a50703dad4f12115ead09b50225583b0ad766939c26e180002e5eb73e01463bbc66fbae1bbfa9ab3dcb081ba67"
    "d3c616744df6098a622c978ad84570dfc6c94325507a7af0f0f99b42db5e762c3a74113d76eed8d11b05802b87db"
    "3ae9c477cc0a0b3f07350111d1a7edb2b90907d8bea1feb45d763e5aa97c3f75ccfcdd04158f1502173a4b6d375b"
    "6062be404f8ae058d7aba3bc0dab6e47fd66280923a50abd0a28f335fc615d5143cb8249611998148d6ec885715a"
    "52a5c4a61bd82819bc2fdc30221e6516552a2620bb0cf6f2388cfa39a58566953764af74a442550883471bb9dafb"
    "fc800c2c04c1fe7549f8670b2288965e29840c1b1874a949f410629e6235aa38a4e3ec0f0722c468bd62534918ac"
    "b82c8139afa5d3a2c6eca2edda703610b1835829bd4fdaf785226e2ab6902f2d7afd71201535588d1b89bd32a7f5"
    "68ab21b66298512c1e1cc53b909734bcd8c685c54d50d184524ba277246a1b4a831a4164a3d882cea4619731835e"
    "f2d07e530a2c18581e3f280d7b50179876fd3499e757f1f684349aa94883330de2d8348a25a3298a5215c6de0c7d"
    "94fcb005be056027930b2f4f252bd4dcccbc1b4b1686c8d82a69d906ecbb23647b8004b70af0ed00b0744f4ca539"
    "daa1d9f1313404132a9d9b21ef27bba3e88690e296b0f0c2d197e77863ac7213c73c93b79eda933ea505d483b2c1"
    "3c2ab9951fd30d8d8e13a07da7dcfade1f8344bd9201db10bb21109424d91f6ade3bb4bedc558e467a6725c954c3"
    "c3e0dbd94d92b94b439a6581866b654da3910cf848ec8fd2e56ab98cdc1a8ca04723c8bfed2eee7a0381461ed760"
    "67df29e1f39acc7ca8747b1d6a29ef40c1e899a8a013daeb554904dee54972417ca7ab13b311a2789bdce007d5e3"
    "31df21ff880704a94818d18ab4c94dfc9a4824811159c93221f0c37e6a89b553f2443ff1638127dce914d66b1c45"
    "f0e6d4f5371da03e2c329c7b01f504770c62bd9459dd8493450dc5a507b7bb0da7b9cf3f550a8b891d251ba20407"
    "ae6469be5ade80baa3ae752d91dd14aa08556318940e39af82995cf44673832bc2d19ac0d48cf6816e2441964ab4"
    "c0fe480187ef0c942d17e5b952c91b962ab9738c4a1de8c9e08a93fa78db00e6245190a7260f3ed68c332230d638"
    "79ddcaf2d1d94312694ae1244e1484b58d0a452d58db2be9366479cfac87d8cdd865496484fe6fc6d96a4fb3639e"
    "d37636fab1907213a756b858700391c9c1cd7672480958cf475ea1d878f7ad055ba23bacf9ae69d16eccb5ff5f2e"
    "190c765274f5ce6c9f80b29a1c05ed78354ee8936795d084b4409796de30953cbc93c9aee25ebeb33c6fa4cb6829"
    "471c1a47027d746a702ab244aa3cfe648c6a6f3fc1ad54481412708e951d29a2b13d3017ab32a8ab4d35d1304fbd"
    "d2cfa5423afe6c40854196732e9bd66d53053cf796e4a2a26c1c6a044b37e93792b5425dfe87384c50ed36aed897"
    "d767a7415d5767fd612350ba1bfb8e9a4252578dba284f7aceec686f94423dfb8738c9893369f1b0e14263cfbc58"
    "fcf1f5aec80334127f7698c241bd29e4d3379001c8463abf4a00cceb536ba26018a5c455188bab8c648fa48e444b"
    "4a14ea8e3cbac64c7f89c28c5952776f6ddf6c3038a12d4e6fba92e38657e6988dab928743d0a2a004a33af10cab"
    "74acf84e8cdd66b8b8539440412baaff0e0d6491f05816178a46a2b47763617c729db5551f4ec6269c574c6a2a86"
    "0175e2ed48829e9726e4833a07e1d5d6490b52151d2e322e8875fd8b3623e371bf80045d0405c5be4185a57dc2e1"
    "b642a5d6402209e95ed2d79d0123f4ef4e74786586e6788fa004567d8a360e0659d0ea745845df82423a2744584c"
    "f5c24dcece484fad170bcfe5bcb2f52e54e2939f20a94a93fbdc95fb125ab9a4ae8651bd634214a7285cdbb8e034"
    "68822d72c9ca2e7628256253d2012c232bf4a69dc2ba0e7908fac41e5895efb20f6242822a12120e2deb7a4543b9"
    "9f2417a8c85296a268c38b2cd4a1083b697cf78b002af7c5855a445551b4950588dd7bf5df1deb0af59257786587"
    "175526ee08bec140011aea156b61617b4fb25cd224aee451bd6f5e05bb5d0f413162168704f41d45ac17377568b7"
    "a005c19ec71dae5301663d4999c0a8a3611375c84f909f23c087b4bd7f4c0018c439bea86e2bc1cec78caeb38523"
    "f795aa576432011f2bddc1b5ecde47c500570d84e871b2ce2d5ac094bd7774e24b27179a2437312960f124bc691c"
    "8f96d31940cd4ce5be41230700ec0f6ec6d02e35f2715e636ffded0930e1432777978d607e374da3cf6a353ec5e0"
    "32bc0b6b0c0a2ba1505e9a0daae43c8dfe89f811d5a1c2090023aa11a0c29689db2d77ee6718470b26f1c365871a"
    "3dce05726fc85c119656a526bb9b346cdb60f1dc09a5228a5aed3831ac2639d03dd094416de94558ba8ffc244537"
    "086a5fb0fdb59f58b33338584ac194d2231dda234c05bb757cc32dd010c22a3b7fe5611bae3d59806e9ec40dbd8e"
    "dba787057ca04a5e2b1d8ed4c843a159dd0e2c9efa462c0ebe4244ab8e0ca4811f41bc6d54adf520034b25beb23f"
    "72b7eac4f425fe27dbc337a1bef16dd57d97e046ad66ee2158bfd3dbbc2728dc9c0a1b35e0c81e52980301862c01"
    "360a435b8b784edb6db3250022a6771e207037515912b15df7e6f4719298663024dee17d1d30f998a6a0747b7b6d"
    "af4666c74b80b5801546333af6a9bc368c25cdb0bc76c1cd3a832664e3bdaf3152c4fd9d9ba62e841a7820a9688a"
    "6301186a906a39844e2609a163598eebc5e3b8775cfe806ed0410eb2c92cf3c60a759c5d5142de8c36246fa8061e"
    "76e2d7aa9e7b66b5b2e0b53f157d37c21f7c1b607eb7859536bc290e332337530c3363557d7a7e6c3a3a1c1a5885"
    "0eb199f8e3872039b55fac79088e3eca2c59ccac5ad5dfacfe5114a2a4b3effdb7a6244c3e2a92bc73f46e4276c3"
    "81d948104ad92ada15958a9b9aa139076cf7e22494f0f2e0ccc9f4bd76480dd7211e5a27914423cf8306aca60f32"
    "bee5b1518d4788d0f329421d0e0519ba10903d39c2980d15c94ac73045c3a22edca9e50c29d175dfda5645348706"
    "e71d3bb114d702a3f090c042117b867746fdc7f805b95fc7b5e93425df8080ca0b4aebdd91762afb509d6dc10919"
    "b376e8dc541201ea23f5ac240ba1a295bc218e7beb56c4fd764a0d30d909186de859541b757b3b9803249d9612cb"
    "b6779560fd21a7954e43519e65882edb56988b47ed9ad13bbb77a76ca61bc2ae44065e68e2a433f1a3635f175174"
    "83bb6e8afbdc9ee0338f50802cdc7f6dc2d0a9e1c6988272e0fe1c1d94ccc559bd97efa2a8b09f84911954242951"
    "d2492c7be1fa25390249ebd9a61765857d8c58dbc1f4b67b0ed866ca24fb530901314883ad46cab2d69388b79561"
    "1994012476a03b19ecb48717638fef1b1c23d35052230d45cf7240f0e73c85adf179d841380ba23d1e8f29981116"
    "ea2801f4529ee373361075a8fd34a1155b017230bef9d42ae403c584850214855a490134480a7b9934ea67d96665"
    "efa98505720da67e0c434548de83c81de654958f335c204dd875e9a286d28c1d870011eb4bb0f4904290146e2419"
    "741645b24559a39d9fba685eb04a0c828fad22d9c6091bea9d8f07c8dd455b3fc4c1a9bb3f8ab1eb8be064c83902"
    "0170620be21235b9e3d31ce6ba778a4c7c085d169acd7af80d0b26273325478e3533b286252f39b411b7b61f68f9"
    "d1516e1f767fe8295c4a06fadd36ca627a23acdc0f7b683b7bd5c7aa17acc65be74a9cbae3d7afee1e79441a38ed"
    "808e7b277fdaac6816d88e7ff5c2b2f1b552a7521fbb542f44ed1336dfac4892683cc49298b0b86351747c192e2b"
    "fc6e06463d3e4f920f24f5807b60fe7435632b101467232eec26a4301dd70d9bdde2e86b5009011c17c573118d88"
    "1249e080399d29105af1b82064eeb4828442af2867e9ec9afeb043fdd8506ccf150a71d980ae9c15c527cd51ce30"
    "0c08e818a4c667541837fa94f2c1aad09113bb8e213568f0148b63e946fe4bd4abcb429d9196d88d4982f2a36156"
    "67788aa6ca2b1fc773b0503f9328bc093c18221316c816ffaeb1ae802a372197a44b1db839178a2103dddf830142"
    "5f6d91952aa01942e51a2ac8ef2198d1d384721c0b3ca324830eb951a69919312ff6019acb0a9549885911eaf5fc"
    "8d824686c2495b79a8e2012028e9aac2678e54566a0a990a6ba06255cb6d7fb5c3815f0767c080c801e416f31108"
    "48279ddddd40289f85d24a4d12232b815cda70955f46d8de7c5922de0af6ea5a63570cdf9167b3951fd32fc786b6"
    "3bd05a8e9bc4460630a1bd5eb693737bc7eef6f10ef30d31aa44f588389f4bd9a9365086e73d892670c912eb80db"
    "9be19b15f89710bbab4ab2489f4fc6eda430b0d755961c728db474b79bb04fbd84ed5f91b02dc2b9f968b0013e2d"
    "e83834440d88ca2782526e60ab63260fa592b77e31ecccfa43e3c4139f864416041078dc63d4eb803d807dc01a2e"
    "6941cb73264f217d62c39edc392162f9b3123f8d74d5a77bb85126d448c411526eaeff55db2466350b3c9c5464d0"
    "7129b9e538728f24010b62ad0e7aa405e6f62246380c12f60e4bf2bbc892ac072dd8a2e0a1e334b893ced5664217"
    "457e030a91d38c9dc183134eb31f8a5e5d9976c8dd3f61170f67845171fc597acc221d84146a7256bf95ffbbff45"
    "aa53e968abce44710f54d37474111b6b0f33ef04e76035ea45d28d9ec4e69c0bf4ea2691fd54715e2075c10c4e1d"
    "1fa0008e3ef73017916293795042f0203c9ecc19684292f692acbb620fc042aa40e96c0e671442c68a2772829109"
    "a22624c0d129a31c3b3169e5820eab6dc8b145b473c0926c08437b40c3b301b5d0691483617bced6441e8245e3f6"
    "204a058441d2a86414d580a5a091d8c4fbbf4f5adc3c04e29a377462a844c7533e349144163d81405f41313b8c71"
    "d0e1a8f0398c4a0dd74c90056a82ed4973945336c7cabd2a1f27dcf1d49b21423d56a18af59d56e680df7a6a6a3f"
    "598817c96a904780e2c90a0fcce6cba567a9e089077c1e6805d2752fd8dc5ce70fcd55e0d4821536473646da929c"
    "6d1a79c03a1fe98a09b13716040ee1323948b2cf0d3bdb0431e2d8245f98644f47853e275807c99aa3a1efa60743"
    "b105664d2d8c17766a496cf5e232bd76268ec310b4021e24a33980426669ccbe4689aa75e83e191331bcf10236b2"
    "0fdf47029d0ee551d3946be6281d55239d78d837c62c575136c8d34ab0a61087f038816ef7337c8b26e4e6d89d7b"
    "931e8c972e8fd45d1fb1dd209f6b6537e519e51b7b8d708a7dcf76dae4ee2b5b31639364124c06daf9ee53f3361a"
    "78b64233c4aa06a1e65a001bf7ced96988a24d6b988359c3237d6dc5fc95921254ecfed4cbfb758091f34e95b172"
    "ed483166fc45387ed9e35ce0ce1dc04dfb9856ab98ea8e6d18e4b9ce1aa0fa10a22fad319ccc46b481e5aeacd7b0"
    "9406285c1732ee1afd24c2f1934e38e8e4e212c1e7a23ab664b0bfd5a96d76b2b7ede57ab2ae2ad767fa02b9d71f"
    "1775080936c403f3a3363b1e90740e735d003e9b53c4a32b3c2285637f0308d786dfb6c5269dc3e18ad62f216c65"
    "19d88c4d0f3e6d094f50f18da36dcd11be1f81a3996b433fd66d43b3f1f367f4143196da1aa3b2c6c7c2a36151a2"
    "87fc2bb68183c74ff3734e0d02dfd23a6fe65c611da7a7734a2e15af64c899a01c3c21fc1b35b2b0b2820a18a439"
    "d48ee45c3d8adc7b3e27d820e2a9756e0890f440c9d0b61d5e4da3e0ea85349e83780d47472772d76ca12797d746"
    "adcce5db753a3a28b7640f7f7b16f2f12ed8a90125462d49f486c262e1836ae22c900579915d8666c30354a94b70"
    "27158b059a5612fa02fa6aa5f309e6c85817a56322292e9253f13183586c34e6ce54511246d1497a9e7c8ea6391b"
    "2a0546c7207b42ab183a069a81a9309e7111a06697271ce329d94abc904e592aa5c352a86729f422aef473d5b6c0"
    "926f8e8eb22ee070dd0ab401ae4be4f72d75d6c4027fcce894f46a3c599440a3c34cbe6e05c8f92dfc820bb8f9f8"
    "13c45b4387aaca67569223b76ffdd52e1078e0ec262f95c83da31a663538914db04b7ee99ecbbc89ca3f3e6b44c9"
    "e00d30ba54523d1aa766e4347ca4a6d3ee9acc7d0dcfa8e0823d0bd3a8ad3293ad3e3688b1e5d48bf9ef04e5c66f"
    "471e43cfa3b3e39c25b90a37417c340e41ec78b7829f4436b23b543cd687f1636c5ba90b51358c4dd9509c7144d5"
    "1b77421b916a7c120b1f3f9c49759ab77bfa761aa7da3d093c6e7cca8902f1ceb4d0a9a6fe20b785f48c8d40713a"
    "bebb2b1a02e1f901fdf18369ca07a527dab3e20ad115ab96b332e8664ea939231c521dacd2d182cff10f2d89dabe"
    "8f3cddb3be51fa69007b5e32fda68d90c0550b5bf89d4c6e3783d0947d3819d2516d0e8785e6b69b9e71d1816d8f"
    "29c7eddb2c8488d90e7b733c918e3e1474476cb4e548607356519d4894f8967836c6a03ef28160f4f8c781771bfc"
    "61073ac9d667eb86172685473a0749690c81ad28bcabbad2c99a1b8b99c92809468e3fed76e37d657bb0451c8bda"
    "2b533855bd31ea8727c9df9c63d3811e4f7ecc3a86f61bc15e7d0e90a8f7783ba1e6a46ba291114089d20cbdd2c8"
    "d5ec18ed9d0e239d398ea73cfc06193f1d4688a295b40b26b45fb540b1402f9d58678949cd61e8cdba927cd85590"
    "a2772c3e77aac4a772443291a0e351c9817b9d122aa8eca32c5e49e1ff1c076cac45d97cdded1c4acc1aed800f0e"
    "4b75c4b10af9f2d8a6f76d45241e8a5c49dee1745eb639cac6860915ea9f88d29dc48918a50e512b820f4804e8bb"
    "23e83254f504dd553c7e451f132a275cf98af97ff79fa94ea2f2448b3fad8d16372b439a35be081ec3deb04c187c"
    "11f2c16844978f46bd7f752211932bd4363b59fd612edce43186260ebedc81ed8fbd8a71f14502de634abb2d5329"
    "ad1fe023225ae4c7ad4aab5a9806e5e1e8bf17dcdb2631f231b1bcb6ad57f5cd2d5f01056c2f0879450706bd3e38"
    "70567f4cccd8efc34841594921654d9e03daec8cf459984baf846675a68d8c171027ae411b97a0bcc30d038556b4"
    "373b06c3d3b6289f9aee62234a06efd9dbeb3f0367713b316e05db5f9d0d375b2741849181482bd78cbe2b1852b8"
    "1472a9bf2f504139a9ce11d0d90544f0908b26fc7adb63e8936274d6a3ff66468911f35c782924d1cb1baccb100a"
    "d856eab3a7cc2256232ae9ad791650787f314e2feefbfb46a70839fb89162e85b9100823ef6d4bf6a9e77073ddd2"
    "96991cd53bdee23d42921d8c930821b86c62f7656656e595ddb050edda850dad895b99e8d1d684b0a0ea741e1092"
    "1c6ba2dcdebbb11f15dbb06f4ffdedd44b659d86fe9f76ad0bc72709a0145496091b2e3a79dd91a537366b69bb1a"
    "05339df9cab1311c0ed81c8e1377e51e3ed5843cb1b7ef084f1889e65bef2c91e25ac02b9d1cd2f6d0acc38e89e5"
    "a918fd7aa5905393600fb6663aaafa753e18ca55a5514e5bf3c18a99719624364bc2cbdd09a1ccf718fb83f0cfa2"
    "58714e2ac7976a483d1cc10e7d079cb9098dbeaaa45aac1d20905651b4914e98019d59e2c4ba3f2cc0fd604899ba"
    "f1676580d46da1ae80c6c34964e27d4b7f8c8450556b54de3c8efabd0818785093ba51c673389d1b8cc10ea7a4f2"
    "713d2c4f291cd5155d5d3c1ff625f0df0b3538b2f08185cee62badb15976b84247b1e1c176785ec368d463afe616"
    "629deeb3af30b95c42c0e3a118beb7d7480c64a7ce8072f2f1ec5da95aa8c21c04a86dcee10f9376daf93467dad4"
    "069a4441c3f0c0d0482e4347e9035eaa02faa37c2446cd04db187ccc63a5e51c4a71b906276dd10a9f7806b1f21e"
    "d8b7423ab3d48c656a9eb4d95663971945196de533c91273980c3e3a209c75f187c8b24e93aecfb1e4d02f21d98f"
    "7762f01b1d58614c441ae91d05ffe0ad0123a26d99d2e444006cdd1f9657ddf4dccdac09a6be7726ef528ba10a62"
    "281a946feee8be29e724daec84943ebab128bf9184800f8611480b26d56624eaed60422b74fe9e7b60f5e1e48c80"
    "9bc531dddb0489c764f75671e760b9d5ed44972ec53334eb41a5671837459756e48b57a1bdbf17ca5084f5a328a8"
    "5383dcfe614ef58613ae36a19c04c142f614ec9598155b34b8c4624c1c6926a47641ae56f4877dcdcab64e357e85"
    "625bc81ba416b2cd9343f3d964633eadc49dba45c64e22276dfe5f";

std::string FromHex(std::string_view hex) {
  std::string out;
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    out += static_cast<char>(std::stoi(std::string(hex.substr(i, 2)), nullptr, 16));
  }
  return out;
}

}  // namespace

TEST(ZipStoredRoundTrip) {
  const auto files =
      ReadZip(Zip({{.name = "a.js", .data = "one"}, {.name = "d/b.txt", .data = ""}}));
  CHECK(files.has_value());
  if (!files) return;
  CHECK(files->size() == 2);
  CHECK((*files)[0].name == "a.js" && (*files)[0].data == "one");
  CHECK((*files)[1].name == "d/b.txt" && (*files)[1].data.empty());
}

TEST(ZipDeflateRoundTrip) {
  const auto files = ReadZip(
      Zip({{.name = "a", .data = "hello", .method = 8},
           {.name = "b", .data = "a", .method = 8, .packed = std::string("\x4B\x04\x00", 3)},
           {.name = "c", .data = "", .method = 8, .packed = std::string("\x03\x00", 2)}}));
  CHECK(files.has_value());
  if (!files) return;
  CHECK(files->size() == 3);
  CHECK((*files)[0].data == "hello");
  CHECK((*files)[1].data == "a");
  CHECK((*files)[2].data.empty());
}

TEST(ZipDataDescriptorFlagAllowed) {
  CHECK(ReadZip(Zip({{.name = "a", .data = "x", .flags = 8}})).has_value());
}

TEST(ZipVisitorSeesFilesInOrderAndCanStop) {
  const std::string zip = Zip({{.name = "a", .data = "1"}, {.name = "b", .data = "2"}});
  std::string seen;
  CHECK(ReadZipEach(zip, [&seen](std::string_view name, std::string_view) {
    seen += name;
    return true;
  }));
  CHECK(seen == "ab");
  seen.clear();
  CHECK(!ReadZipEach(zip, [&seen](std::string_view name, std::string_view) {
    seen += name;
    return false;
  }));
  CHECK(seen == "a");
}

TEST(ZipBadDirectoryHandsOverNothing) {
  std::string zip = Zip({{.name = "a", .data = "1"}, {.name = "../b", .data = "2"}});
  int calls = 0;
  CHECK(!ReadZipEach(zip, [&calls](std::string_view, std::string_view) {
    ++calls;
    return true;
  }));
  CHECK(calls == 0);
}

TEST(ZipFoldersAndMetadataAreFine) {
  const auto files = ReadZip(Zip({{.name = "dir/"},
                                  {.name = "_metadata/"},
                                  {.name = "_metadata/verified_contents.json", .data = "{}"},
                                  {.name = "dir/a", .data = "x"}}));
  CHECK(files.has_value());
  if (!files) return;
  CHECK(files->size() == 2);
  CHECK((*files)[0].name == "_metadata/verified_contents.json");
  CHECK((*files)[1].name == "dir/a");
}

TEST(ZipFolderWithDataFails) { CHECK(Fails({{.name = "dir/", .data = "x"}})); }

TEST(ZipEmptyZip) {
  const auto files = ReadZip(Zip({}));
  CHECK(files.has_value() && files->empty());
}

TEST(ZipCrcMismatch) { CHECK(Fails({{.name = "a", .data = "abc", .crc = 1}})); }

TEST(ZipTruncated) {
  const std::string zip = Zip({{.name = "a", .data = "abc"}});
  CHECK(ReadZip(zip).has_value());
  CHECK(!ReadZip(zip.substr(0, zip.size() - 1)).has_value());
  CHECK(!ReadZip(zip.substr(0, 10)).has_value());
  CHECK(!ReadZip("").has_value());
}

TEST(ZipRangesPastTheirLimitFail) {
  // Stored, so the sizes agree and only the range check can fail.
  // One byte past the end of the data: the first byte of the directory, which would make the CRC
  // right if the range were not checked.
  CHECK(Fails({{.name = "a", .data = "abcP", .packed = "abc", .packed_size = 4}}));
  CHECK(Fails({{.name = "a", .data = "abc", .size = 50, .packed_size = 50}}));
  CHECK(Fails({{.name = "a", .data = "x", .local_at = 5000}}));
  CHECK(Fails({{.name = "a", .data = "x", .local_at = 0xFFFFFFFF}}));
  CHECK(!ReadZip(Zip({{.name = "a", .data = "x"}}, {.directory_at = 5000})).has_value());
  CHECK(!ReadZip(Zip({{.name = "a", .data = "x"}}, {.directory_at = 0xFFFFFFFF})).has_value());
  CHECK(!ReadZip(Zip({{.name = "a", .data = "x"}}, {.directory_size = 5000})).has_value());
  CHECK(!ReadZip(Zip({{.name = "a", .data = "x"}}, {.directory_size = 0xFFFFFFFF})).has_value());
}

TEST(ZipNameMismatchBetweenLocalAndCentral) {
  CHECK(Fails({{.name = "a.js", .data = "x", .local_name = "b.js"}}));
  CHECK(Fails({{.name = "a.js", .data = "x", .local_name = "a.jsx"}}));
}

TEST(ZipEncryptedFails) { CHECK(Fails({{.name = "a", .data = "x", .flags = 1}})); }

TEST(ZipUnsupportedMethodFails) { CHECK(Fails({{.name = "a", .data = "x", .method = 12}})); }

TEST(ZipSaturatedFieldsFail) {
  // Deflate, so the stored-size check cannot be what fails.
  CHECK(Fails({{.name = "a", .data = "x", .method = 8, .packed_size = 0xFFFFFFFF}}));
  CHECK(Fails({{.name = "a", .data = "x", .method = 8, .size = 0xFFFFFFFF}}));
  // A real directory of 0xFFFF files, with a limit above it: only the saturated count fails.
  std::vector<Item> items;
  for (int i = 0; i < 0xFFFF; ++i) items.push_back({.name = std::to_string(i)});
  CHECK(!ReadZip(Zip(items), {.most_files = 70'000}).has_value());
  items.pop_back();
  CHECK(ReadZip(Zip(items), {.most_files = 70'000}).has_value());
}

TEST(ZipZip64MarkersAloneAreFine) {
  // A ZIP64 extra field (id 1, 8 bytes) and a ZIP64 end locator, with no field saturated.
  std::string extra;
  Put16(extra, 1);
  Put16(extra, 8);
  Put32(extra, 0);
  Put32(extra, 0);
  std::string locator;
  Put32(locator, 0x07064b50);
  Put32(locator, 0);
  Put32(locator, 0);
  Put32(locator, 0);
  CHECK(ReadZip(Zip({{.name = "a", .data = "x", .extra = extra}}, {.before_end = locator}))
            .has_value());
}

TEST(ZipTotalOverLimit) {
  const std::vector<Item> items = {{.name = "a", .data = "12345"}, {.name = "b", .data = "12345"}};
  CHECK(ReadZip(Zip(items), {.most_bytes = 10}).has_value());
  CHECK(!ReadZip(Zip(items), {.most_bytes = 9}).has_value());
}

TEST(ZipFileCountOverLimit) {
  const std::vector<Item> items = {{.name = "a"}, {.name = "d/"}, {.name = "b"}};
  CHECK(ReadZip(Zip(items), {.most_files = 3}).has_value());
  CHECK(!ReadZip(Zip(items), {.most_files = 2}).has_value());
}

TEST(ZipInflatedSizeDiffersFromDeclared) {
  CHECK(Fails({{.name = "a", .data = "hello", .method = 8, .size = 3}}));
  // The CRC is that of the data padded with zeros, so only the size can fail.
  CHECK(Fails({{.name = "a",
                .data = "hello",
                .method = 8,
                .crc = Crc(std::string("hello\0\0\0\0", 9)),
                .size = 9}}));
  CHECK(Fails({{.name = "a", .data = "", .method = 8, .packed = std::string("\x4B\x04\x00", 3)}}));
}

TEST(ZipDynamicHuffmanWithBackReferences) {
  const std::string text = BigText();
  const std::string packed = FromHex(kBigDeflatedHex);
  CHECK(text.size() > 32'768);
  CHECK(((static_cast<uint8_t>(packed[0]) >> 1) & 3) == 2);
  const auto files = ReadZip(Zip({{.name = "big", .data = text, .method = 8, .packed = packed}}));
  CHECK(files && files->size() == 1 && (*files)[0].data == text);
}

TEST(ZipStoredSizesMustAgree) { CHECK(Fails({{.name = "a", .data = "abc", .size = 2}})); }

TEST(ZipDeflateMustEndExactly) {
  // Not final, then bytes left after the end.
  CHECK(Fails({{.name = "a", .data = "abc", .method = 8, .packed = StoredBlock("abc", false)}}));
  CHECK(Fails({{.name = "a", .data = "", .method = 8, .packed = std::string("\x03\x00\x00", 3)}}));
  CHECK(Fails({{.name = "a", .data = "abc", .method = 8, .packed = std::string("\x01\x03", 2)}}));
}

TEST(ZipEndRecordMustReachTheEnd) {
  CHECK(!ReadZip(Zip({{.name = "a", .data = "x"}}, {.after = "junk"})).has_value());
  // A fake end record inside the comment is not the one that counts.
  const std::string fake = std::string("PK\x05\x06") + std::string(18, '\x01') + "end";
  const auto files = ReadZip(Zip({{.name = "a", .data = "x"}}, {.comment = fake}));
  CHECK(files && files->size() == 1 && (*files)[0].name == "a");
}

TEST(ZipCountMustMatchDirectory) {
  CHECK(!ReadZip(Zip({{.name = "a"}, {.name = "b"}}, {.count = 1})).has_value());
  CHECK(!ReadZip(Zip({{.name = "a"}}, {.count = 2})).has_value());
}

TEST(ZipUnsafeNamesFail) {
  for (const char* name :
       {"../a",   "a/../b",  "..",         ".",       "/a",    "C:/a",     "a:b",  "a\\b",
        "a//b",   "a/./b",   "CON",        "con.txt", "a/NUL", "nul .txt", "Com1", "lpt9.x",
        "CONIN$", "conout$", "aux.tar.gz", "prn",     "a./b",  "a /b",     "a.",   "a ",
        "a?b",    "a*b",     "a<b",        "a>b",     "a|b",   "a\"b",     ""}) {
    CHECK(NameFails(name));
  }
  CHECK(NameFails(std::string("a\x01")));
  CHECK(NameFails(std::string("a\0b", 3)));
  CHECK(NameFails("COM\xC2\xB9"));
  CHECK(NameFails("lpt\xC2\xB2.txt"));
  CHECK(NameFails("com\xC2\xB3 "));
  // Not UTF-8: a lone continuation byte, an overlong dot, a surrogate.
  CHECK(NameFails("a\x80"));
  CHECK(NameFails("a\xC0\xAE"));
  CHECK(NameFails("a\xED\xA0\x80"));
}

TEST(ZipNameLimits) {
  CHECK(!NameFails(std::string(1024, 'a')));
  CHECK(NameFails(std::string(1025, 'a')));
  std::string deep = "a";
  for (int i = 1; i < 64; ++i) deep += "/a";
  CHECK(!NameFails(deep));
  CHECK(NameFails(deep + "/a"));
}

TEST(ZipFineNames) {
  for (const char* name :
       {"a", "a.js", "dir/sub/a.js", "console.js", "com10", "comma", "nul_x", "aux1", "a b",
        ".hidden", "..x", "x..y", "caf\xC3\xA9", "_locales/en/m.json"}) {
    CHECK(!NameFails(name));
  }
}

TEST(ZipDuplicateNamesFail) {
  CHECK(Fails({{.name = "A.js", .data = "1"}, {.name = "a.js", .data = "2"}}));
  CHECK(Fails({{.name = "a", .data = "1"}, {.name = "a", .data = "2"}}));
  CHECK(Fails({{.name = "D/"}, {.name = "d/"}}));
  CHECK(Fails({{.name = "d/"}, {.name = "d", .data = "x"}}));
}
