#include "learning/WeightedTTT.h"

#include <optional>
#include <queue>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

Weight followWord(
    const WeightedAutomaton& automaton,
    const WeightAlgebra& algebra,
    StateId state,
    const Word& word
) {
    Weight weight = algebra.identity();
    for (Symbol symbol : word) {
        weight = algebra.combine(
            weight,
            automaton.transitionWeight(state, symbol)
        );
        state = automaton.nextState(state, symbol);
    }
    return weight;
}

Word concatenate(const Word& prefix, const Word& suffix) {
    Word result = prefix;
    result.insert(result.end(), suffix.begin(), suffix.end());
    return result;
}

}

WeightedTTT::WeightedTTT(
    MembershipOracle& membershipOracle,
    EquivalenceOracle& equivalenceOracle,
    const WeightAlgebra& algebra,
    const std::vector<Symbol>& alphabet,
    std::optional<WordPairAdvice> advice
)
    : membershipOracle_(membershipOracle),
      equivalenceOracle_(equivalenceOracle),
      algebra_(algebra),
      alphabet_(alphabet),
      advice_(advice),
      residualFunction_(membershipOracle_, algebra_),
      discriminationTree_(AccessSequence{}, residualFunction_) {
}

bool WeightedTTT::refine(const Word& counterexample) {
    for (std::size_t prefixLength = 1;
         prefixLength <= counterexample.size();
         ++prefixLength) {
        Word prefix(
            counterexample.begin(),
            counterexample.begin() + prefixLength
        );
        const std::size_t leavesBeforeSift =
            discriminationTree_.accessSequences().size();
        AccessSequence oldAccessSequence =
            discriminationTree_.sift(prefix);

        if (oldAccessSequence.word() == prefix) {
            if (discriminationTree_.accessSequences().size() >
                leavesBeforeSift) {
                return true;
            }
            continue;
        }

        for (std::size_t suffixStart = prefixLength;
             suffixStart <= counterexample.size();
             ++suffixStart) {
            Word suffix(
                counterexample.begin() + suffixStart,
                counterexample.end()
            );

            Weight targetResidual =
                residualFunction_.compute(prefix, suffix);
            Weight representativeResidual =
                residualFunction_.compute(
                    oldAccessSequence.word(),
                    suffix
                );

            if (!algebra_.equal(targetResidual, representativeResidual)) {
                discriminationTree_.split(
                    oldAccessSequence,
                    AccessSequence(prefix),
                    suffix
                );
                return true;
            }
        }
    }

    return false;
}

std::optional<Word> WeightedTTT::checkAdvice(
    const WeightedAutomaton& hypothesis
) {
    if (!advice_.has_value() || advice_->type != AdviceType::Eq) {
        return std::nullopt;
    }

    ++adviceCheckCount_;

    std::vector<std::optional<Word>> accessWords(
        hypothesis.numberOfStates()
    );
    std::queue<StateId> pending;
    const StateId initialState = hypothesis.initialState();
    accessWords[initialState] = Word{};
    pending.push(initialState);

    while (!pending.empty()) {
        const StateId state = pending.front();
        pending.pop();
        for (Symbol symbol : alphabet_) {
            const StateId nextState = hypothesis.nextState(state, symbol);
            if (accessWords[nextState].has_value()) {
                continue;
            }
            Word accessWord = accessWords[state].value();
            accessWord.push_back(symbol);
            accessWords[nextState] = std::move(accessWord);
            pending.push(nextState);
        }
    }

    for (StateId state = 0; state < accessWords.size(); ++state) {
        if (!accessWords[state].has_value()) {
            continue;
        }

        const Weight afterU = followWord(
            hypothesis,
            algebra_,
            state,
            advice_->u
        );
        const Weight afterV = followWord(
            hypothesis,
            algebra_,
            state,
            advice_->v
        );
        if (algebra_.equal(afterU, afterV)) {
            continue;
        }

        const Word wordU = concatenate(accessWords[state].value(), advice_->u);
        const Word wordV = concatenate(accessWords[state].value(), advice_->v);
        const Weight targetU = membershipOracle_.query(wordU);
        const Weight targetV = membershipOracle_.query(wordV);
        if (!algebra_.equal(targetU, hypothesis.evaluate(wordU))) {
            return wordU;
        }
        if (!algebra_.equal(targetV, hypothesis.evaluate(wordV))) {
            return wordV;
        }

        throw std::runtime_error(
            "Advice is violated, but its words do not distinguish "
            "the hypothesis from the target"
        );
    }

    return std::nullopt;
}

WeightedAutomaton WeightedTTT::learn() {
    while (true) {
        HypothesisBuilder builder(
            residualFunction_,
            discriminationTree_
        );
        const WordPairAdvice* advice =
            advice_.has_value() ? &advice_.value() : nullptr;
        std::optional<WeightedAutomaton> hypothesis;
        hypothesis.emplace(builder.build(alphabet_));

        std::optional<Word> counterexample = checkAdvice(hypothesis.value());
        if (counterexample.has_value()) {
            if (!refine(counterexample.value())) {
                throw std::runtime_error(
                    "Advice counterexample does not provide a "
                    "distinguishable residual"
                );
            }
            continue;
        }

        if (advice != nullptr && advice->type == AdviceType::Eq) {
            hypothesis.emplace(builder.build(alphabet_, advice));
        }

        counterexample =
            equivalenceOracle_.findCounterexample(hypothesis.value());

        if (!counterexample.has_value()) {
            return std::move(hypothesis.value());
        }

        if (!refine(counterexample.value())) {
            throw std::runtime_error(
                "Counterexample does not provide a distinguishable residual"
            );
        }
    }
}

std::size_t WeightedTTT::adviceCheckCount() const {
    return adviceCheckCount_;
}
