# Input must be the subtree rooted at Ath9kEthernetController, never all enX.
# IOBSD.h defines kIOBSDNameKey as "BSD Name". Keep the old spelling only
# for compatibility with saved diagnostic fixtures.
BEGIN { FS = "\"" }
/"(BSD Name|IOBSDName)"/ && $4 ~ /^en[0-9]+$/ { print $4; exit }
