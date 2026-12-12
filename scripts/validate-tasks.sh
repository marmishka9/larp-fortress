#!/usr/bin/env bash
# Валидация файлов задач и этапов. Использует ruby (psych есть на macOS).
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

ruby - <<'RUBY'
require "yaml"

REQUIRED = %w[id milestone title goal zone contracts depends_on parallel_safe checks acceptance report]
OWNERS = %w[orchestrator architect coder content tester perf reviewer critic integrator]
errors = []
ids = {}

def check_task(t, file, errors, ids)
  REQUIRED.each do |k|
    errors << "#{file}: #{t["id"] || "?"}: missing #{k}" unless t.key?(k)
  end
  id = t["id"].to_s
  unless id =~ /\A[A-Z][A-Z0-9]*(?:[-.][A-Z0-9]+)+\z/
    errors << "#{file}: bad id #{id.inspect}"
  end
  errors << "#{file}: duplicate id #{id}" if ids.key?(id)
  ids[id] = file
  if t["parallel_safe"] == false
    r = t["reason"].to_s
    errors << "#{file}: #{id}: parallel_safe=false needs reason >= 20 chars" if r.length < 20
  end
  if t.key?("owner") && !OWNERS.include?(t["owner"])
    errors << "#{file}: #{id}: bad owner #{t["owner"].inspect}"
  end
  checks = t["checks"]
  if checks.is_a?(Hash)
    errors << "#{file}: #{id}: checks.build missing" unless checks.key?("build")
    errors << "#{file}: #{id}: checks.test missing" unless checks.key?("test")
  end
end

Dir.glob("tasks/**/*.yaml").sort.each do |file|
  next if File.basename(file).start_with?("schema")
  doc = YAML.load_file(file)
  next unless doc.is_a?(Hash)

  if doc["tasks"].is_a?(Array)
    doc["tasks"].each { |t| check_task(t, file, errors, ids) }
    doc["waves"]&.each do |w|
      n = w["parallel"].to_i
      errors << "#{file}: wave #{w["name"]}: parallel #{n} > 6" if n > 6
    end
  elsif doc["id"]
    check_task(doc, file, errors, ids)
  else
    errors << "#{file}: not a task or milestone file"
  end
end

if errors.empty?
  puts "tasks ok: #{ids.size}"
else
  warn "task validation failed:"
  errors.each { |e| warn " - #{e}" }
  exit 1
end
RUBY
