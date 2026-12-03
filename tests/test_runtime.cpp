#include "addition/ai_optimizer.hpp"
#include "addition/bridge.hpp"
#include "addition/chain.hpp"
#include "addition/config.hpp"
#include "addition/consensus_engine.hpp"
#include "addition/contract_engine.hpp"
#include "addition/decentralized_node.hpp"
#include "addition/mempool.hpp"
#include "addition/miner.hpp"
#include "addition/p2p.hpp"
#include "addition/pouw_compute.hpp"
#include "addition/pouw_storage.hpp"
#include "addition/privacy.hpp"
#include "addition/private_messaging.hpp"
#include "addition/rpc_access.hpp"
#include "addition/rpc_server.hpp"
#include "addition/staking.hpp"
#include "addition/token_engine.hpp"
#include "addition/wallet_keys.hpp"

#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <stdlib.h>
#endif

namespace {

std::filesystem::path make_temp_dir(const std::string& tag) {
    const auto root = std::filesystem::temp_directory_path() / ("addition-runtime-test-" + tag);
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    return root;
}

void set_master_key() {
    const char* key = "addition-research-privacy-master-key-32";
#ifdef _WIN32
    _putenv_s("ADDITION_PRIVACY_MASTER_KEY", key);
#else
    setenv("ADDITION_PRIVACY_MASTER_KEY", key, 1);
#endif
}

bool expect_contains(const std::string& hay, const std::string& needle, const char* label) {
    if (hay.find(needle) == std::string::npos) {
        std::cerr << "test failed: " << label << " missing [" << needle << "] in [" << hay << "]\n";
        return false;
    }
    return true;
}

bool expect_eq(const std::string& got, const std::string& want, const char* label) {
    if (got != want) {
        std::cerr << "test failed: " << label << " got [" << got << "] want [" << want << "]\n";
        return false;
    }
    return true;
}

// Field must be its own whitespace-delimited token, and the value must be the
// entire integer (so bench_verify_ok=20 is 20, not 2, and a prefixed name misses).
bool parse_exact_uint_field(const std::string& text, const std::string& key, unsigned long long& value) {
    const std::string prefix = key + "=";
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) {
            ++i;
        }
        if (i >= text.size()) {
            break;
        }
        const std::size_t begin = i;
        while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i]))) {
            ++i;
        }
        if (text.compare(begin, prefix.size(), prefix) != 0 || (i - begin) <= prefix.size()) {
            continue;
        }
        const char* first = text.data() + begin + prefix.size();
        const char* last = text.data() + i;
        unsigned long long parsed = 0;
        const auto parsed_result = std::from_chars(first, last, parsed);
        if (parsed_result.ec != std::errc{} || parsed_result.ptr != last) {
            return false;
        }
        value = parsed;
        return true;
    }
    return false;
}

bool expect_exact_uint_field(const std::string& text,
                             const std::string& key,
                             unsigned long long want,
                             const char* label) {
    unsigned long long got = 0;
    if (!parse_exact_uint_field(text, key, got) || got != want) {
        std::cerr << "test failed: " << label << " field " << key << " want " << want;
        if (parse_exact_uint_field(text, key, got)) {
            std::cerr << " got " << got;
        } else {
            std::cerr << " (missing or not an integer)";
        }
        std::cerr << " in [" << text << "]\n";
        return false;
    }
    return true;
}

bool reject_loose_bench_verify_ok(const std::string& text, const char* label) {
    if (text.find("bench_verify_ok=2") == std::string::npos) {
        std::cerr << "test failed: " << label << " fixture is not a loose substring match\n";
        return false;
    }
    unsigned long long got = 0;
    if (parse_exact_uint_field(text, "bench_verify_ok", got) && got == 2ULL) {
        std::cerr << "test failed: " << label << " accepted as bench_verify_ok=2 in [" << text << "]\n";
        return false;
    }
    return true;
}

bool test_bench_verify_ok_field_parsing() {
    unsigned long long got = 0;
    if (!parse_exact_uint_field("bench_verify_ok=20", "bench_verify_ok", got) || got != 20ULL ||
        !parse_exact_uint_field("bench_verify_ok=21", "bench_verify_ok", got) || got != 21ULL) {
        std::cerr << "test failed: multi-digit bench_verify_ok must parse as the full integer\n";
        return false;
    }
    if (parse_exact_uint_field("xbench_verify_ok=2", "bench_verify_ok", got) ||
        parse_exact_uint_field("prefix_bench_verify_ok=2", "bench_verify_ok", got) ||
        parse_exact_uint_field("bench_verify_ok=2extra", "bench_verify_ok", got) ||
        parse_exact_uint_field("bench_verify_ok=", "bench_verify_ok", got)) {
        std::cerr << "test failed: prefixed or non-integer bench_verify_ok must not parse\n";
        return false;
    }
    if (!reject_loose_bench_verify_ok("bench_verify_ok=20", "reject 20") ||
        !reject_loose_bench_verify_ok("bench_verify_ok=21", "reject 21") ||
        !reject_loose_bench_verify_ok("xbench_verify_ok=2", "reject prefixed name") ||
        !reject_loose_bench_verify_ok("prefix_bench_verify_ok=2", "reject prefix_ field") ||
        !reject_loose_bench_verify_ok("bench_submitted=0 bench_verify_ok=20 bench_mined_txs=0", "reject 20 among fields")) {
        return false;
    }
    if (!expect_exact_uint_field("bench_verify_ok=2", "bench_verify_ok", 2, "exact 2") ||
        !expect_exact_uint_field("bench_submitted=0 bench_verify_ok=2 bench_mined_txs=0", "bench_verify_ok", 2, "exact 2 among fields") ||
        !expect_exact_uint_field("bench_verify_samples=20 bench_verify_ok=2 bench_verify_ms=21", "bench_verify_ok", 2, "exact 2 beside similar fields") ||
        !expect_exact_uint_field("xbench_verify_ok=21 bench_verify_ok=2", "bench_verify_ok", 2, "exact 2 ignores prefixed name")) {
        return false;
    }
    return true;
}

} // namespace

int main() {
    if (!test_bench_verify_ok_field_parsing()) {
        return 1;
    }
    set_master_key();

    addition::ChainConfig easy = addition::testnet_chain_config();
    easy.initial_difficulty_target = 0xFFFFFFFFFFFFFFFFULL;
    easy.min_difficulty_target = 0xFFFFFFFFFFFFFFFFULL;
    easy.max_difficulty_target = 0xFFFFFFFFFFFFFFFFULL;
    // On-chain staking with small throwaway parameters for the RPC flow.
    easy.staking_activation_height = 0;
    easy.stake_min_amount = 10;
    easy.stake_maturity = 1;
    easy.stake_unbond_delay = 2;
    easy.stake_min_live_tickets = 1000; // votes optional in this single-node test
    addition::Chain chain(easy);
    addition::Mempool mempool;
    addition::Miner miner(chain, mempool);
    addition::StakingEngine staking;
    addition::TokenEngine tokens;
    addition::PrivacyPool privacy;
    addition::ContractEngine contracts(&tokens, &privacy);
    addition::BridgeEngine bridge;
    addition::PeerNetwork peers;
    addition::ConsensusEngine consensus;
    addition::PoUWStorageEngine pouw_storage;
    addition::PoUWComputeEngine pouw_compute;
    addition::PrivateMessagingEngine private_messaging;
    addition::AIRoutingOptimizer ai_optimizer;
    addition::WalletKeys keys{};
    try {
        keys = addition::generate_wallet_keys();
    } catch (const std::exception& e) {
        std::cerr << "test failed: generate_wallet_keys: " << e.what() << '\n';
        return 1;
    }
    addition::DecentralizedNode node("self",
                                     keys.public_key,
                                     keys.private_key,
                                     chain,
                                     mempool,
                                     peers,
                                     consensus);
    const auto rpc_dir = make_temp_dir("rpc");
    addition::RpcServer rpc(chain,
                            mempool,
                            miner,
                            staking,
                            contracts,
                            bridge,
                            tokens,
                            peers,
                            consensus,
                            privacy,
                            pouw_storage,
                            pouw_compute,
                            private_messaging,
                            ai_optimizer,
                            node,
                            false,
                            true,
                            (rpc_dir / "wallets").string());

    const auto selftest = rpc.handle_command("crypto_selftest");
    if (selftest.rfind("ok:", 0) != 0) {
        std::cerr << "test failed: crypto_selftest: " << selftest << '\n';
        return 1;
    }
    if (selftest.find("sha3_512=real") == std::string::npos ||
        selftest.find("memory_hard=real") == std::string::npos) {
        std::cerr << "test failed: crypto_selftest must prove real SHA3-512 + memory_hard: "
                  << selftest << '\n';
        return 1;
    }

    const auto created = rpc.handle_command("createwallet miner");
    if (!expect_contains(created, "algo=ml-dsa-87", "createwallet algo")) {
        return 1;
    }
    const auto addr_pos = created.find("address=");
    const auto addr_end = created.find(' ', addr_pos);
    const auto miner_addr = created.substr(addr_pos + 8, addr_end - addr_pos - 8);

    std::string error;
    std::string mined_hash;
    if (!miner.mine_next_block(miner_addr, 200, 1, mined_hash, error)) {
        std::cerr << "test failed: mine: " << error << '\n';
        return 1;
    }
    const auto bal0 = rpc.handle_command("getbalance " + miner_addr);
    if (!expect_eq(bal0, "50", "getbalance after mine")) {
        return 1;
    }

    if (!miner.mine_next_block(miner_addr, 200, 1, mined_hash, error)) {
        std::cerr << "test failed: mine 2: " << error << '\n';
        return 1;
    }
    // Legacy off-chain staking (minted outside the cap) is gone.
    if (!expect_contains(rpc.handle_command("stake_reward 100"), "off-chain staking removed", "stake_reward removed") ||
        !expect_contains(rpc.handle_command("stake_claim " + miner_addr), "off-chain staking removed", "stake_claim removed")) {
        return 1;
    }
    // sign_message no longer takes a private key.
    if (!expect_contains(rpc.handle_command("sign_message " + std::string(200, 'a') + " 6869"),
                         "raw private keys are not accepted", "sign_message rejects raw key") ||
        !expect_contains(rpc.handle_command("sign_message miner 6869"), "pq=", "sign_message by wallet name")) {
        return 1;
    }
    if (!expect_contains(rpc.handle_command("stake miner 5"), "stake below minimum", "stake min")) {
        return 1;
    }
    const auto stake = rpc.handle_command("stake miner 40");
    if (!expect_contains(stake, "ok:stake_lock", "stake")) {
        return 1;
    }
    const auto tpos = stake.find("ticket=") + 7;
    const auto ticket_id = stake.substr(tpos, stake.find(' ', tpos) - tpos);
    if (!miner.mine_next_block(miner_addr, 200, 1, mined_hash, error)) {
        std::cerr << "test failed: mine stake: " << error << '\n';
        return 1;
    }
    if (!expect_eq(rpc.handle_command("staked " + miner_addr), "40", "staked after stake") ||
        !expect_contains(rpc.handle_command("stake_tickets " + miner_addr), "ticket=" + ticket_id, "stake_tickets") ||
        !expect_contains(rpc.handle_command("stake_info"), "total_staked=40", "stake_info")) {
        return 1;
    }
    if (!expect_contains(rpc.handle_command("stake_autovote on miner"), "ok:auto_vote=on", "autovote on") ||
        !expect_contains(rpc.handle_command("stake_autovote status"), miner_addr, "autovote status") ||
        !expect_contains(rpc.handle_command("stake_autovote off miner"), "ok:auto_vote=off", "autovote off")) {
        return 1;
    }
    const auto unstake = rpc.handle_command("unstake miner " + ticket_id);
    if (!expect_contains(unstake, "ok:stake_unlock", "unstake")) {
        return 1;
    }
    if (!miner.mine_next_block(miner_addr, 200, 1, mined_hash, error)) {
        std::cerr << "test failed: mine unstake: " << error << '\n';
        return 1;
    }
    if (!expect_eq(rpc.handle_command("staked " + miner_addr), "0", "staked after unstake")) {
        return 1;
    }

    if (!expect_eq(rpc.handle_command("token_create AAA alice 100000 1000"), "ok", "token_create AAA") ||
        !expect_eq(rpc.handle_command("token_create BBB alice 100000 1000"), "ok", "token_create BBB")) {
        return 1;
    }
    if (!expect_eq(rpc.handle_command("token_mint AAA alice bob 50"), "ok", "token_mint") ||
        !expect_eq(rpc.handle_command("token_transfer AAA alice bob 10"), "ok", "token_transfer")) {
        return 1;
    }
    if (!expect_eq(rpc.handle_command("token_balance AAA alice"), "990", "token_balance alice") ||
        !expect_eq(rpc.handle_command("token_balance AAA bob"), "60", "token_balance bob")) {
        return 1;
    }
    const auto info = rpc.handle_command("token_info AAA");
    if (!expect_contains(info, "symbol=AAA", "token_info symbol") ||
        !expect_contains(info, "total_supply=1050", "token_info supply")) {
        return 1;
    }

    const std::string nft_meta = "https://example.com/nft/item1.png#sha3-512:deadbeef";
    const auto minted_nft = rpc.handle_command("nft_mint COL item1 alice " + nft_meta);
    if (!expect_eq(minted_nft, "ok", "nft_mint")) {
        return 1;
    }
    if (!expect_eq(rpc.handle_command("nft_owner COL item1"), "alice", "nft_owner after mint")) {
        return 1;
    }
    if (!expect_eq(rpc.handle_command("nft_transfer COL item1 alice bob"), "ok", "nft_transfer")) {
        return 1;
    }
    if (!expect_eq(rpc.handle_command("nft_owner COL item1"), "bob", "nft_owner after transfer")) {
        return 1;
    }
    const auto nft_info = rpc.handle_command("nft_info COL item1");
    if (!expect_contains(nft_info, "owner=bob", "nft_info owner") ||
        !expect_contains(nft_info, std::string("metadata=") + nft_meta, "nft_info metadata")) {
        return 1;
    }

    if (!expect_eq(rpc.handle_command("swap_tvl"), "tvl=0", "swap_tvl empty")) {
        return 1;
    }
    if (!expect_eq(rpc.handle_command("swap_pool_create AAA BBB 30"), "ok", "swap_pool_create")) {
        return 1;
    }
    if (!expect_eq(rpc.handle_command("add_liquidity AAA BBB alice 200 200"), "ok", "add_liquidity")) {
        return 1;
    }
    const auto pool = rpc.handle_command("swap_pool_info AAA BBB");
    if (!expect_contains(pool, "reserve_AAA=200", "pool reserve A") ||
        !expect_contains(pool, "reserve_BBB=200", "pool reserve B")) {
        return 1;
    }
    if (!expect_eq(rpc.handle_command("swap_tvl"), "tvl=400", "swap_tvl live reserves")) {
        return 1;
    }
    const auto quote = rpc.handle_command("swap_quote AAA BBB 10");
    if (quote.rfind("error:", 0) == 0 || quote == "0") {
        std::cerr << "test failed: swap_quote: " << quote << '\n';
        return 1;
    }
    const auto swapped = rpc.handle_command("swap_exact_in AAA BBB alice 10 1");
    if (swapped.rfind("error:", 0) == 0) {
        std::cerr << "test failed: swap_exact_in: " << swapped << '\n';
        return 1;
    }
    const auto alice_aaa = std::stoull(rpc.handle_command("token_balance AAA alice"));
    const auto alice_bbb = std::stoull(rpc.handle_command("token_balance BBB alice"));
    if (alice_aaa != 780 || alice_bbb <= 800) {
        std::cerr << "test failed: swap did not move balances aaa=" << alice_aaa
                  << " bbb=" << alice_bbb << '\n';
        return 1;
    }

    const auto cid = rpc.handle_command("contract_deploy alice kvstore");
    if (cid.rfind("error:", 0) == 0 || cid.empty()) {
        std::cerr << "test failed: contract_deploy: " << cid << '\n';
        return 1;
    }
    if (!expect_eq(rpc.handle_command("contract_call " + cid + " set counter 7"), "ok", "contract set")) {
        return 1;
    }
    if (!expect_eq(rpc.handle_command("contract_call " + cid + " add counter 3"), "10", "contract add")) {
        return 1;
    }
    if (!expect_eq(rpc.handle_command("contract_call " + cid + " get counter 0"), "10", "contract get")) {
        return 1;
    }

    const auto prep = rpc.handle_command("privacy_note_prepare 5");
    if (!expect_contains(prep, "verifier=sha3_opening", "prepare verifier") ||
        !expect_contains(prep, "claim=opening_not_zk", "prepare claim")) {
        return 1;
    }
    const auto trap_pos = prep.find("trapdoor=");
    const auto cm_pos = prep.find("commitment=");
    const auto nf_pos = prep.find("nullifier=");
    const auto trap = prep.substr(trap_pos + 9, prep.find(' ', trap_pos) - trap_pos - 9);
    const auto cm = prep.substr(cm_pos + 11, prep.find(' ', cm_pos) - cm_pos - 11);
    const auto nf = prep.substr(nf_pos + 10, prep.find(' ', nf_pos) - nf_pos - 10);
    const auto mint_open = rpc.handle_command("privacy_mint_open alice 5 " + cm + " " + nf + " " + trap);
    if (!expect_contains(mint_open, "ok:note_id=", "privacy_mint_open")) {
        return 1;
    }
    const auto note_id = mint_open.substr(std::string("ok:note_id=").size(),
                                          mint_open.find(' ') == std::string::npos
                                              ? std::string::npos
                                              : mint_open.find(' ') - std::string("ok:note_id=").size());
    const auto spent = rpc.handle_command("privacy_spend_open alice " + note_id + " bob 2 " + trap);
    if (!expect_contains(spent, "ok:spent", "privacy_spend_open")) {
        return 1;
    }
    const auto pstatus = rpc.handle_command("privacy_status");
    if (!expect_contains(pstatus, "opening_verifier=sha3_opening", "privacy_status verifier") ||
        !expect_contains(pstatus, "privacy_mode=sha3_opening", "privacy_status mode") ||
        !expect_contains(pstatus, "privacy_ok=true", "privacy_status ok")) {
        return 1;
    }
    if (pstatus.find("strict_zk_mode") != std::string::npos ||
        pstatus.find("SNARK") != std::string::npos ||
        pstatus.find("bulletproof") != std::string::npos) {
        std::cerr << "test failed: privacy_status must not claim ZK: " << pstatus << '\n';
        return 1;
    }
    std::string zk_mode_err;
    if (privacy.set_native_verifier_mode("groth16", zk_mode_err) ||
        zk_mode_err.find("SHA3 opening") == std::string::npos) {
        std::cerr << "test failed: groth16 mode must fail as SHA3 opening: " << zk_mode_err << '\n';
        return 1;
    }
    addition::Transaction junk{};
    junk.signer = "bench_signer";
    junk.signer_pubkey = "bench_pub";
    junk.signature = "pq=bench|privacy";
    junk.outputs.push_back(addition::TxOutput{"bench_to", 1});
    if (mempool.submit(junk)) {
        std::cerr << "test failed: mempool accepted unspendable junk\n";
        return 1;
    }
    const auto bench = rpc.handle_command("benchmark_objective 1 2");
    if (!expect_contains(bench, "bench_submitted=0", "bench submitted") ||
        !expect_exact_uint_field(bench, "bench_verify_ok", 2, "bench verify") ||
        !expect_contains(bench, "bench_mined_txs=0", "bench mined txs") ||
        !expect_contains(bench, "privacy_claim=opening_not_zk", "bench claim") ||
        !expect_contains(bench, "research_goal_is_not_a_measurement=true", "bench goal label")) {
        return 1;
    }
    if (bench.find("objective_tps_ok") != std::string::npos) {
        std::cerr << "test failed: benchmark must not treat 100000 TPS as a fact: " << bench << '\n';
        return 1;
    }
    const auto mine_after_bench = rpc.handle_command("mine " + miner_addr);
    if (mine_after_bench.rfind("mined block", 0) != 0) {
        std::cerr << "test failed: mine after benchmark: " << mine_after_bench << '\n';
        return 1;
    }
    const auto pstat = rpc.handle_command("protocol_status");
    if (!expect_contains(pstat, "measured_last_mine_ms=", "protocol measured mine") ||
        !expect_contains(pstat, "privacy_claim=opening_not_zk", "protocol claim") ||
        !expect_contains(pstat, "privacy_zk_roadmap=shielded_stark_v1_experimental_unaudited", "protocol zk roadmap") ||
        !expect_contains(pstat, "pouw_storage_check=first_nibble_parity", "protocol pouw") ||
        !expect_contains(pstat, "research_goal_is_not_a_measurement=true", "protocol goal")) {
        return 1;
    }
    if (pstat.find("objective_tps_ok") != std::string::npos ||
        pstat.find("objective_100_ok") != std::string::npos) {
        std::cerr << "test failed: protocol_status overclaim: " << pstat << '\n';
        return 1;
    }
    const auto sync_none = rpc.handle_command("sync");
    if (sync_none.find("error: no peer") == std::string::npos) {
        std::cerr << "test failed: sync without peer: " << sync_none << '\n';
        return 1;
    }

    const auto zk_bad = rpc.handle_command("privacy_mint_zk alice 1 aa bb cc dd");
    if (zk_bad.rfind("error:", 0) != 0) {
        std::cerr << "test failed: privacy_mint_zk stub/garbage must error, got " << zk_bad << '\n';
        return 1;
    }
    const auto zk_v1_bad = rpc.handle_command("privacy_mint_zk_v1 alice 1 aa bb cc dd");
    if (zk_v1_bad.rfind("error:", 0) != 0 || zk_v1_bad.find("removed") == std::string::npos) {
        std::cerr << "test failed: privacy_mint_zk_v1 must be removed, got " << zk_v1_bad << '\n';
        return 1;
    }

    if (rpc.handle_command("mine", false).find("error:") != 0 ||
        rpc.handle_command("createwallet eve", false).find("error:") != 0) {
        std::cerr << "test failed: untrusted RPC must reject mine/createwallet\n";
        return 1;
    }
    if (!addition::is_public_read_command("getblockraw") ||
        addition::is_public_read_command("mine") ||
        addition::is_public_read_command("wallet_send")) {
        std::cerr << "test failed: public allowlist\n";
        return 1;
    }

    if (!peers.add_peer("127.0.0.1:28545") || !peers.add_peer("34.27.30.115:28545") ||
        !peers.add_peer("self")) {
        std::cerr << "test failed: add loopback/public/self peers\n";
        return 1;
    }
    const auto trusted_info = rpc.handle_command("getinfo", true);
    const auto public_info = rpc.handle_command("getinfo", false);
    if (!expect_contains(trusted_info, "privacy_mode=sha3_opening", "trusted getinfo mode") ||
        !expect_contains(trusted_info, "privacy_ok=true", "trusted getinfo privacy_ok") ||
        !expect_contains(trusted_info, "privacy_claim=opening_not_zk", "trusted getinfo claim") ||
        !expect_contains(trusted_info, "privacy_zk_roadmap=shielded_stark_v1_experimental_unaudited", "trusted getinfo zk roadmap") ||
        !expect_contains(trusted_info, "privacy_zk_backend=", "trusted getinfo zk backend") ||
        !expect_contains(trusted_info, "privacy_verifier=sha3_opening", "trusted getinfo verifier") ||
        !expect_contains(public_info, "privacy_mode=sha3_opening", "public getinfo mode") ||
        !expect_contains(public_info, "privacy_ok=true", "public getinfo privacy_ok") ||
        !expect_contains(public_info, "privacy_verifier=sha3_opening", "public getinfo verifier") ||
        !expect_contains(public_info, "privacy_claim=opening_not_zk", "public getinfo claim")) {
        return 1;
    }
    if (trusted_info.find("privacy_claim=zk_v1") != std::string::npos ||
        public_info.find("privacy_claim=zk_v1") != std::string::npos) {
        std::cerr << "test failed: getinfo must not claim zk_v1 while stubbed\n";
        return 1;
    }
    if (trusted_info.find("127.0.0.1:28545") == std::string::npos) {
        std::cerr << "test failed: trusted getinfo must keep loopback for sync: " << trusted_info << '\n';
        return 1;
    }
    if (public_info.find("127.0.0.1") != std::string::npos ||
        public_info.find("self") != std::string::npos ||
        public_info.find("localhost") != std::string::npos) {
        std::cerr << "test failed: public getinfo leaked loopback/self: " << public_info << '\n';
        return 1;
    }
    if (!expect_contains(public_info, "peers=1", "public getinfo counts only public IPv4")) {
        return 1;
    }
    const auto trusted_peers = rpc.handle_command("peers", true);
    const auto public_peers = rpc.handle_command("peers", false);
    if (trusted_peers.find("127.0.0.1:28545") == std::string::npos) {
        std::cerr << "test failed: trusted peers must keep loopback: " << trusted_peers << '\n';
        return 1;
    }
    if (public_peers.find("127.0.0.1") != std::string::npos ||
        public_peers.find("self") != std::string::npos ||
        public_peers.find("34.27.30.115:28545") == std::string::npos) {
        std::cerr << "test failed: public peers must be non-loopback IPv4 only: " << public_peers << '\n';
        return 1;
    }

    const auto json_get = addition::dispatch_public_read_rpc(
        rpc, "GET /jsonrpc?method=getinfo HTTP/1.1\r\n\r\n");
    if (json_get.find("\"jsonrpc\":\"2.0\"") == std::string::npos ||
        json_get.find("network=testnet") == std::string::npos ||
        json_get.find("application/json") == std::string::npos ||
        json_get.find("127.0.0.1") != std::string::npos) {
        std::cerr << "test failed: public JSON getinfo: " << json_get << '\n';
        return 1;
    }
    const auto json_write = addition::dispatch_public_read_rpc(
        rpc, "GET /jsonrpc?method=mine HTTP/1.1\r\n\r\n");
    if (json_write.find("command disabled on public RPC") == std::string::npos) {
        std::cerr << "test failed: public JSON must reject mine: " << json_write << '\n';
        return 1;
    }
    const char* public_json_blocked[] = {
        "wallet_send",
        "stake",
        "unstake",
        "swap_exact_in",
        "add_liquidity",
    };
    for (const char* write_method : public_json_blocked) {
        const auto json_blocked = addition::dispatch_public_read_rpc(
            rpc, std::string("GET /jsonrpc?method=") + write_method + " HTTP/1.1\r\n\r\n");
        if (json_blocked.find("command disabled on public RPC") == std::string::npos) {
            std::cerr << "test failed: public JSON must reject " << write_method
                      << ": " << json_blocked << '\n';
            return 1;
        }
    }
    const auto json_raw = addition::dispatch_public_read_rpc(
        rpc, "GET /jsonrpc?method=getblockraw&params=1 HTTP/1.1\r\n\r\n");
    if (json_raw.find("ok:BLKDATA|") == std::string::npos &&
        json_raw.find("\"result\"") == std::string::npos) {
        std::cerr << "test failed: public JSON getblockraw: " << json_raw << '\n';
        return 1;
    }

    std::filesystem::remove_all(rpc_dir);
    std::cout << "all runtime function tests passed\n";
    return 0;
}
