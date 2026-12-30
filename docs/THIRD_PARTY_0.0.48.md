# Referências de código 0.0.48

- Linux ath9k: commit `2687c848e57820651b9f69d30c4710f4219f7dbf`; arquivos mac.h/ar9002_mac.c/mac.c, calib.c/ar9002_calib.c, ani.c/ani.h/ar5008_phy.c e registros correspondentes. Construtor de descritores de referência mantido sob a licença ISC presente no arquivo. Os novos adaptadores/planejadores conservam os avisos pertinentes.
- Supplicant/RSN: reaproveitado de Ath10kMac 0.0.91 fornecido neste projeto; sem CommonCrypto no kernel. Os vetores de handshake/rekey anteriores também são usados.
- SHA1/HMAC e encapsulamento CCMP: implementação portável desta revisão; AEAD confrontado com a RFC 3610, vetor 1: https://www.rfc-editor.org/rfc/rfc3610.txt .
- TinyAES: https://github.com/kokke/tiny-AES-c/tree/23856752fbd139da0b8ca6e471a13d5bcc99a08d , arquivos aes.c/aes.h/unlicense.txt conferidos byte a byte. Unlicense acompanha a fonte. CBC/CTR desativados no build; só ECB serve de primitiva para CCMP e unwrap.
- Cabeçalhos IONetworkingFamily: interfaces públicas Apple e MacKernelSDK presente no Ath10kMac 0.0.91, usados na checagem x86_64 Darwin; não são distribuídos novamente no ZIP.

- TinyAES/aes.c: SHA256 `f7f78b44654efd3542b6886923dd05194286807ebcfeb078ea05d21fe901ee9e`
- TinyAES/aes.h: SHA256 `9f74a4de3bd11621ff6e8fb9b352b060f699e6c1c67f81a22d104aacad61a23b`
- TinyAES/unlicense.txt: SHA256 `7e12e5df4bae12cb21581ba157ced20e1986a0508dd10d0e8a4ab9a4cf94e85c`
