#pragma once
// The public half of the key that signs official updates. A board installs an update
// only if it carries a signature made with the matching private key (kept off GitHub,
// as the UPDATE_SIGNING_KEY secret). To use your own key, make a pair with
// tools/sign_update.py --new-key and replace this text.
namespace ota {
constexpr char UPDATE_PUBLIC_KEY[] = R"KEY(-----BEGIN PUBLIC KEY-----
MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEfKBkSSgzkkAgmOX/A46p26vs3bgL
ZP3f6TaEVltvtCLOPl6fLIO7R3AMOk0HPOwL7swtUo9bqyJhTgm/Ra4cIw==
-----END PUBLIC KEY-----
)KEY";
}
