// DEV_ORACLE CLI for the offline fixture-measurement tool. Prints a
// deterministic JSON report of every constant a corpus_runner
// FixtureDescriptor pins, measured live from a pspautotests .prx and its
// .expected sibling. See fixture_measure.hpp for exactly what is measured
// and how. This program's stdout is its product (JSON); it does no other
// logging, matching the tools/census DEV_ORACLE precedent.

#include "fixture_measure.hpp"

#include <cstdio>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  if (argc < 3 || argc > 4) {
    std::cerr << "usage: psprecomp-fixture-measure <prx-path> <artifact-id> "
                "[expected-path]\n";
    return 2;
  }
  const std::string prx_path = argv[1];
  const std::string artifact_id = argv[2];
  const std::string expected_path = argc == 4 ? argv[3] : std::string();

  const auto measured = psprecomp::fixture_measure::measure_fixture(
      prx_path, expected_path, artifact_id);
  std::cout << psprecomp::fixture_measure::to_json(measured);
  if (!measured.ok) {
    std::cerr << "fixture-measure: " << measured.diagnostic << "\n";
    return 1;
  }
  return 0;
}
