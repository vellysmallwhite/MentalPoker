pub const DECK_CARDS: u8 = 52;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct DecodedCard {
    pub suit: u8,
    pub legacy_rank: u8,
    pub evaluation_rank: u8,
}

pub fn decode_card_index(index: u8) -> Option<DecodedCard> {
    if index >= DECK_CARDS {
        return None;
    }
    let suit = index / 13;
    let legacy_rank = index % 13 + 1;
    Some(DecodedCard {
        suit,
        legacy_rank,
        evaluation_rank: if legacy_rank == 1 { 14 } else { legacy_rank },
    })
}

pub fn canonical_card_layout() -> Vec<u8> {
    let mut output = Vec::with_capacity(usize::from(DECK_CARDS) * 4);
    for index in 0..DECK_CARDS {
        let card = decode_card_index(index).expect("bounded card index");
        output.extend_from_slice(&[index, card.suit, card.legacy_rank, card.evaluation_rank]);
    }
    output
}

#[cfg(test)]
mod tests {
    use super::{DECK_CARDS, canonical_card_layout, decode_card_index};

    #[test]
    fn layout_covers_all_legacy_cards() {
        assert_eq!(canonical_card_layout().len(), usize::from(DECK_CARDS) * 4);
        assert_eq!(
            decode_card_index(0).expect("ace of hearts").evaluation_rank,
            14
        );
        assert_eq!(
            decode_card_index(51).expect("king of spades").legacy_rank,
            13
        );
        assert!(decode_card_index(52).is_none());
    }
}
